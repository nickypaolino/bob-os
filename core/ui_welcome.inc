/* h1 - Boot Welcome A1 (Bobbi & Ripley) + Auto-Load 4-Slot CARTRIDGE BAY C + Flash Trash Undo.
 * Included by ui.c right after ui_pattern.inc so it shares toasts, button state, and gfx primitives. */

enum { BOOT_NONE = 0, BOOT_WELCOME = 1, BOOT_SLOTS = 2 };

static int boot_stage;
static f32 welcome_t;
static const H1SlotOps *slot_ops;
static int slot_cur;                              /* focused cartridge bay 0..3 */
static int slot_del_arm = -1;                     /* 0..3 when BK8 pressed once; -1 none */
static uint32_t slot_del_ms;
static int slot_save_hold;                        /* 1 while SAVE held in Cartridge Bay (0.8s safe write) */
static uint32_t slot_save_ms;

SMALL void h1_slot_ops(const H1SlotOps *ops) { slot_ops = ops; }
SMALL int h1_boot_stage(void) { return boot_stage; }

static SMALL void slots_open(void)
{
    boot_stage = BOOT_SLOTS;
    slot_cur = (slot_ops && slot_ops->active) ? iclamp(slot_ops->active(), 0, 3) : 0;
    slot_del_arm = -1;
    slot_save_hold = 0;
    page = PG_HOME;
    mix_open = 0;
    set_open = 0;
    pt_drop_holds();
}

SMALL void h1_boot_welcome(void)
{
    boot_stage = BOOT_WELCOME;
    welcome_t = 0.0f;
    slot_del_arm = -1;
    slot_save_hold = 0;
    page = PG_HOME;
    mix_open = 0;
}

static SMALL void slots_do_save(int s)
{
    char msg[20], *d;
    slot_del_arm = -1;
    slot_save_hold = 0;
    if (!slot_ops || !slot_ops->save) {
        toast("NO FLASH OPS", 0, 0, 0, -1);
        return;
    }
    if (slot_ops->save(s) == 0) {
        d = put_s(msg, "SAVED SLOT 0");
        put_i(d, s + 1);
        toast(msg, 0, 0, 0, -1);
    } else
        toast("SAVE FAILED", 0, 0, 0, -1);
}

static SMALL void slots_do_undo(void)
{
    int orig = (slot_ops && slot_ops->trash_origin) ? slot_ops->trash_origin() : -1;
    char msg[20], *d;
    slot_del_arm = -1;
    if (!slot_ops || !slot_ops->undo || orig < 0) {
        toast("TRASH EMPTY", 0, 0, 0, -1);
        return;
    }
    if (slot_ops->undo() == 0) {
        slot_cur = iclamp(orig, 0, 3);
        d = put_s(msg, "RESTORED 0");
        put_i(d, slot_cur + 1);
        toast(msg, 0, 0, 0, -1);
    } else
        toast("UNDO FAILED", 0, 0, 0, -1);
}

static SMALL void boot_tick(f32 dt)
{
    if (boot_stage == BOOT_WELCOME) {
        welcome_t += dt;
        if (welcome_t >= 2.6f)
            slots_open();
    } else if (boot_stage == BOOT_SLOTS) {
        if (slot_del_arm >= 0 && (now - slot_del_ms) > 3000u)
            slot_del_arm = -1;
        if (slot_save_hold && (now - slot_save_ms) >= 800u) {
            btn_fired[H1_BTN_SAVE] = 3;
            slots_do_save(slot_cur);
        }
    }
}

static SMALL int boot_button(int btn, int down)
{
    /* Runtime toggle: SEQ + GLO (or GLO + SEQ) opens/closes Cartridge Bay C from anywhere */
    if (down && boot_stage != BOOT_WELCOME &&
        ((btn == H1_BTN_GLO && (btn_held >> H1_BTN_SEQ & 1u) && btn_fired[H1_BTN_SEQ] != 2) ||
         (btn == H1_BTN_SEQ && (btn_held >> H1_BTN_GLO & 1u)))) {
        btn_held |= 1u << btn;
        btn_fired[H1_BTN_SEQ] = btn_fired[H1_BTN_GLO] = 3;
        seq_tap_ms = 0;
        if (boot_stage == BOOT_SLOTS)
            boot_stage = BOOT_NONE;
        else
            slots_open();
        return 1;
    }
    if (boot_stage == BOOT_NONE)
        return 0;
    if (boot_stage == BOOT_WELCOME) {
        if (down) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            slots_open();
        } else {
            btn_held &= ~(1u << btn);
        }
        return 1;
    }
    /* BOOT_SLOTS (Cartridge Bay C) */
    if (down) {
        btn_held |= 1u << btn;
        btn_ms[btn] = now;
        btn_fired[btn] = 3;
        if (btn == H1_BTN_HOME) {
            btn_fired[btn] = 0;                   /* release exits Bay; 700ms hold triggers universal HUSH panic */
            return 1;
        }
        if (btn == H1_BTN_PLAY) {
            char msg[32], *d;
            int act = (slot_ops && slot_ops->active) ? slot_ops->active() : -1;
            slot_save_hold = 0;
            slot_del_arm = -1;
            if (slot_ops && slot_ops->load && slot_cur != act)
                slot_ops->load(slot_cur);
            d = put_s(msg, "WELCOME TO SONG 666 (");
            d = put_i(d, slot_cur + 1);
            put_s(d, ")");
            boot_stage = BOOT_NONE;
            btn_held = 0;
            toast(msg, 0, 0, 0, -1);
            toast_t = -0.6f;                      /* bold confirmation flash (~1.8s) */
            return 1;
        }
        if (btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) {
            if (btn == H1_BTN_OCTDN && (btn_held >> H1_BTN_EDIT & 1u)) {
                slots_do_undo();
                return 1;
            }
            slot_cur = (slot_cur + (btn == H1_BTN_OCTUP ? 1 : 3)) & 3;
            slot_del_arm = -1;
            return 1;
        }
        if (btn == H1_BTN_SAVE) {
            int act = (slot_ops && slot_ops->active) ? slot_ops->active() : -1;
            H1SlotMeta m;
            int occ = (slot_ops && slot_ops->meta && slot_ops->meta(slot_cur, &m) == 0 && m.used);
            if ((btn_held >> H1_BTN_EDIT & 1u) || slot_cur == act || !occ) {
                slots_do_save(slot_cur);
            } else {
                slot_save_hold = 1;
                slot_save_ms = now;
            }
            return 1;
        }
        return 1;
    }
    /* Key-up in BOOT_SLOTS */
    btn_held &= ~(1u << btn);
    if (btn == H1_BTN_HOME && !btn_fired[btn]) {
        slot_save_hold = 0;
        slot_del_arm = -1;
        boot_stage = BOOT_NONE;
        btn_held = 0;
        return 1;
    }
    if (btn == H1_BTN_SAVE && slot_save_hold) {
        slot_save_hold = 0;
        toast("HOLD SAVE TO OVERWRITE", 0, 0, 0, -1);
    }
    return 1;
}

static SMALL int boot_key(int key, int down)
{
    int w, b;
    if (boot_stage == BOOT_NONE)
        return 0;
    if (boot_stage == BOOT_WELCOME) {
        if (down)
            slots_open();
        return 1;
    }
    /* BOOT_SLOTS */
    if (!down)
        return 1;
    for (w = 0; w < 4 && WHITE_KEY[w] != key; w++)
        ;
    if (w < 4) {
        slot_cur = w;
        slot_del_arm = -1;
        return 1;
    }
    for (b = 0; b < 11 && BLACK_KEY[b] != key; b++)
        ;
    if (b == 7) {                                 /* BK8: 2-step safe delete -> Flash Trash */
        H1SlotMeta m;
        int occ = (slot_ops && slot_ops->meta && slot_ops->meta(slot_cur, &m) == 0 && m.used);
        if (!occ) {
            toast("SLOT EMPTY", 0, 0, 0, -1);
            return 1;
        }
        if (slot_del_arm == slot_cur && (now - slot_del_ms) <= 3000u) {
            slot_del_arm = -1;
            if (slot_ops && slot_ops->del && slot_ops->del(slot_cur) == 0)
                toast("MOVED TO TRASH", 0, 0, 0, -1);
            else
                toast("DEL FAILED", 0, 0, 0, -1);
        } else {
            slot_del_arm = slot_cur;
            slot_del_ms = now;
            toast("DEL? BK8 AGAIN", 0, 0, 0, -1);
        }
        return 1;
    }
    if (b == 9) {                                 /* BK10: Flash Trash Undo */
        slots_do_undo();
        return 1;
    }
    return 1;
}

static SMALL int boot_encoder(int enc, int d)
{
    if (boot_stage == BOOT_NONE)
        return 0;
    if (boot_stage == BOOT_SLOTS && (enc == H1_ENC_SELECT || enc == H1_ENC_K1)) {
        slot_cur = (slot_cur + (d > 0 ? 1 : 3)) & 3;
        slot_del_arm = -1;
    }
    return 1;
}

static SMALL int boot_key_leds(uint32_t *out)
{
    uint32_t m = 0;
    int s, blink = fractf(tsec * 3.5f) < 0.5f;
    if (boot_stage == BOOT_NONE)
        return 0;
    if (boot_stage == BOOT_WELCOME) {
        *out = 0;
        return 1;
    }
    for (s = 0; s < 4; s++) {
        H1SlotMeta sm;
        int occ = (slot_ops && slot_ops->meta && slot_ops->meta(s, &sm) == 0 && sm.used);
        if (s == slot_cur ? blink : occ)
            m |= 1u << WHITE_KEY[s];
    }
    if (slot_del_arm >= 0 && blink)
        m |= 1u << BLACK_KEY[7];
    if (slot_ops && slot_ops->trash_origin && slot_ops->trash_origin() >= 0)
        m |= 1u << BLACK_KEY[9];
    *out = m;
    return 1;
}

static SMALL int boot_button_leds(uint32_t *out)
{
    uint32_t m = 0;
    int blink = fractf(tsec * 3.0f) < 0.5f;
    if (boot_stage == BOOT_NONE)
        return 0;
    if (boot_stage == BOOT_WELCOME) {
        *out = 0;
        return 1;
    }
    m |= (1u << H1_BTN_PLAY) | (1u << H1_BTN_HOME);
    if (slot_save_hold || (btn_held >> H1_BTN_EDIT & 1u))
        m |= blink ? (1u << H1_BTN_SAVE) : 0u;
    *out = m;
    return 1;
}

/* ---- Welcome A1 Art (Bobbi & Ripley, Pentagram + Tide Eye + Twin Volcanoes) ---------------- */
static SMALL void wlc_box(f32 x, f32 y, f32 w, f32 h, f32 lw, f32 a)
{
    g_rect(x, y, w, lw, a);
    g_rect(x, y + h - lw, w, lw, a);
    g_rect(x, y, lw, h, a);
    g_rect(x + w - lw, y, lw, h, a);
}

static SMALL void wlc_pentagram(f32 cx, f32 cy, f32 r, f32 rot, f32 a)
{
    f32 px[5], py[5];
    int i;
    g_ring(cx, cy, r, 1.5f, a * 0.55f);
    for (i = 0; i < 5; i++) {
        f32 t = -0.25f + rot + 0.2f * (f32)i;
        px[i] = cx + r * cos_turns(t);
        py[i] = cy + r * sin_turns(t);
    }
    for (i = 0; i < 5; i++) {
        int j = (i + 2) % 5;
        g_line(px[i], py[i], px[j], py[j], 2.0f, a);
    }
}

static SMALL void wlc_eye(f32 cx, f32 cy, f32 rx, f32 ry, f32 open, f32 a)
{
    f32 h = ry * open;
    if (h < 1.5f) {
        g_line(cx - rx, cy, cx + rx, cy, 1.8f, a);
        return;
    }
    g_ellipse(cx, cy, rx, h, 2.0f, a);
    g_ring(cx, cy, h * 0.72f, 1.6f, a * 0.85f);
    g_ellipse(cx, cy, h * 0.22f, h * 0.68f, 0.0f, a);
    g_glow(cx, cy, rx * 0.9f, a * 0.35f);
}

static SMALL void wlc_volcanoes(f32 t)
{
    static const f32 v1[6] = {0.0f, 239.0f, 52.0f, 186.0f, 126.0f, 239.0f};
    static const f32 v2[6] = {114.0f, 239.0f, 188.0f, 184.0f, 240.0f, 239.0f};
    int i;
    g_fill(v1, 3, 0.22f);
    g_fill(v2, 3, 0.26f);
    g_line(0.0f, 239.0f, 52.0f, 186.0f, 1.6f, 0.68f);
    g_line(52.0f, 186.0f, 126.0f, 239.0f, 1.6f, 0.68f);
    g_line(114.0f, 239.0f, 188.0f, 184.0f, 1.6f, 0.68f);
    g_line(188.0f, 184.0f, 240.0f, 239.0f, 1.6f, 0.68f);
    for (i = 0; i < 12; i++) {
        f32 p = fractf(t * 1.35f + (f32)i * 0.17f);
        f32 vx = (i & 1) ? 188.0f : 52.0f;
        f32 vy = (i & 1) ? 184.0f : 186.0f;
        f32 dx = (f32)((i % 5) - 2) * 14.0f;
        g_disc(vx + dx * p, vy - 42.0f * p + 36.0f * p * p, 2.1f * (1.0f - p * 0.6f), 1.0f - p);
    }
}

static SMALL void wlc_bobbi(f32 cx, f32 cy, f32 sc, f32 dir, f32 anim, f32 a)
{
    f32 chx = cx + 11.0f * sc * dir, chy = cy + 1.0f * sc;
    f32 hx = cx + 13.0f * sc * dir, hy = cy - 11.0f * sc;
    f32 ear_tw = sin_turns(anim * 0.64f) * 1.2f * sc;
    f32 wag = sin_turns(anim * 1.11f) * 4.5f * sc;
    f32 e1[6] = {hx - 4.0f * sc * dir, hy - 4.0f * sc, hx - 9.0f * sc * dir, hy - 17.0f * sc + ear_tw, hx + 0.5f * sc * dir, hy - 6.0f * sc};
    f32 e2[6] = {hx + 1.0f * sc * dir, hy - 5.0f * sc, hx + 5.0f * sc * dir, hy - 16.0f * sc - ear_tw, hx + 5.5f * sc * dir, hy - 3.0f * sc};
    g_line(cx - 13.0f * sc * dir, cy + 1.0f * sc, cx + 10.0f * sc * dir, cy - 2.0f * sc, 7.5f * sc, a * 0.45f);
    g_line(cx - 13.0f * sc * dir, cy - 2.0f * sc, cx + 10.0f * sc * dir, cy - 5.0f * sc, 1.5f * sc, a * 0.9f);
    g_ellipse(chx, chy, 6.0f * sc, 7.2f * sc, 0.0f, a * 0.96f);
    g_line(chx + 2.0f * sc * dir, chy - 4.0f * sc, chx + 6.0f * sc * dir, chy + 4.0f * sc, 2.2f * sc, a);
    g_disc(hx, hy, 6.2f * sc, a * 0.50f);
    g_ring(hx, hy, 6.2f * sc, 1.3f * sc, a * 0.92f);
    g_fill(e1, 3, a * 0.55f);
    g_fill(e2, 3, a * 0.55f);
    g_line(hx - 4.0f * sc * dir, hy - 5.0f * sc, hx - 7.5f * sc * dir, hy - 14.0f * sc + ear_tw, 1.6f * sc, a * 0.92f);
    g_line(hx + 2.0f * sc * dir, hy - 5.0f * sc, hx + 4.2f * sc * dir, hy - 13.0f * sc - ear_tw, 1.6f * sc, a * 0.92f);
    g_line(hx + 0.5f * sc * dir, hy - 5.5f * sc, hx + 3.5f * sc * dir, hy - 0.5f * sc, 2.4f * sc, a);
    g_ellipse(hx + 6.5f * sc * dir, hy + 1.5f * sc, 4.4f * sc, 3.0f * sc, 0.0f, a * 0.96f);
    g_mode(G_PAINT);
    g_disc(hx + 10.2f * sc * dir, hy + 0.5f * sc, 1.5f * sc, 0.0f);
    g_mode(G_MAX);
    g_disc(hx + 2.5f * sc * dir, hy - 1.8f * sc, 1.6f * sc, 1.0f);
    g_line(cx + 8.0f * sc * dir, cy + 4.0f * sc, cx + 10.0f * sc * dir, cy + 16.0f * sc, 2.2f * sc, a * 0.95f);
    g_line(cx + 4.0f * sc * dir, cy + 4.0f * sc, cx + 5.0f * sc * dir, cy + 16.0f * sc, 2.0f * sc, a * 0.72f);
    g_line(cx - 10.0f * sc * dir, cy + 3.0f * sc, cx - 12.0f * sc * dir, cy + 16.0f * sc, 2.2f * sc, a * 0.85f);
    g_line(cx - 6.0f * sc * dir, cy + 3.0f * sc, cx - 7.0f * sc * dir, cy + 16.0f * sc, 2.0f * sc, a * 0.62f);
    g_line(cx - 13.0f * sc * dir, cy, cx - 22.0f * sc * dir, cy - 8.0f * sc + wag, 3.2f * sc, a * 0.90f);
}

static SMALL void wlc_ripley(f32 cx, f32 cy, f32 sc, f32 dir, f32 anim, f32 a)
{
    f32 hx = cx + 13.0f * sc * dir, hy = cy - 11.5f * sc;
    f32 ear_bob = sin_turns(anim * 0.80f) * 1.4f * sc;
    f32 wag = sin_turns(anim * 1.03f + 0.13f) * 4.0f * sc;
    f32 fbx = hx - 5.2f * sc * dir, fby = hy - 6.8f * sc;
    f32 ftx = hx - 12.2f * sc * dir, fty = hy - 0.8f * sc + ear_bob;
    f32 e_up[6] = {hx + 0.5f * sc * dir, hy - 4.5f * sc, hx + 4.8f * sc * dir, hy - 18.5f * sc, hx + 5.6f * sc * dir, hy - 3.0f * sc};
    f32 e_fl[6] = {hx - 1.5f * sc * dir, hy - 4.8f * sc, fbx, fby, ftx, fty};
    g_line(cx - 15.0f * sc * dir, cy + 1.0f * sc, cx + 10.0f * sc * dir, cy - 2.0f * sc, 7.2f * sc, a * 0.42f);
    g_line(cx - 15.0f * sc * dir, cy - 2.2f * sc, cx + 9.0f * sc * dir, cy - 5.0f * sc, 1.5f * sc, a * 0.92f);
    g_line(cx - 14.0f * sc * dir, cy + 4.0f * sc, cx + 8.0f * sc * dir, cy + 2.2f * sc, 1.2f * sc, a * 0.58f);
    g_line(cx + 8.0f * sc * dir, cy - 2.0f * sc, hx - 1.0f * sc * dir, hy + 4.0f * sc, 5.6f * sc, a * 0.44f);
    g_line(cx + 6.5f * sc * dir, cy - 5.2f * sc, cx + 12.2f * sc * dir, cy - 1.6f * sc, 2.5f * sc, a * 0.98f);
    g_disc(cx + 12.6f * sc * dir, cy - 0.5f * sc, 1.6f * sc, a);
    g_disc(hx, hy, 5.8f * sc, a * 0.46f);
    g_ring(hx, hy, 5.8f * sc, 1.35f * sc, a * 0.92f);
    g_fill(e_up, 3, a * 0.52f);
    g_line(hx + 0.8f * sc * dir, hy - 5.0f * sc, hx + 4.8f * sc * dir, hy - 18.5f * sc, 1.6f * sc, a * 0.96f);
    g_line(hx + 4.8f * sc * dir, hy - 18.5f * sc, hx + 5.4f * sc * dir, hy - 3.5f * sc, 1.4f * sc, a * 0.88f);
    g_line(hx + 2.8f * sc * dir, hy - 6.5f * sc, hx + 4.3f * sc * dir, hy - 14.5f * sc, 1.1f * sc, a * 0.72f);
    g_fill(e_fl, 3, a * 0.58f);
    g_line(hx - 1.5f * sc * dir, hy - 5.0f * sc, fbx, fby, 1.7f * sc, a * 0.98f);
    g_line(fbx, fby, ftx, fty, 2.0f * sc, a * 0.98f);
    g_line(hx - 3.2f * sc * dir, hy - 3.2f * sc, ftx + 1.5f * sc * dir, fty + 0.8f * sc, 1.3f * sc, a * 0.82f);
    g_ellipse(hx + 6.4f * sc * dir, hy + 1.2f * sc, 4.6f * sc, 2.8f * sc, 0.0f, a * 0.45f);
    g_ellipse(hx + 6.4f * sc * dir, hy + 1.2f * sc, 4.6f * sc, 2.8f * sc, 1.2f * sc, a * 0.88f);
    g_line(hx + 3.2f * sc * dir, hy + 2.5f * sc, hx + 7.5f * sc * dir, hy + 2.6f * sc, 1.5f * sc, a * 0.82f);
    g_disc(hx + 2.4f * sc * dir, hy - 1.6f * sc, 1.65f * sc, 1.0f);
    g_line(cx + 8.0f * sc * dir, cy + 3.0f * sc, cx + 9.0f * sc * dir, cy + 10.0f * sc, 2.2f * sc, a * 0.55f);
    g_line(cx + 9.0f * sc * dir, cy + 9.0f * sc, cx + 10.0f * sc * dir, cy + 16.5f * sc, 2.2f * sc, a * 0.96f);
    g_line(cx + 4.0f * sc * dir, cy + 3.0f * sc, cx + 4.5f * sc * dir, cy + 10.0f * sc, 2.0f * sc, a * 0.45f);
    g_line(cx + 4.5f * sc * dir, cy + 9.0f * sc, cx + 5.0f * sc * dir, cy + 16.5f * sc, 2.0f * sc, a * 0.80f);
    g_line(cx - 11.0f * sc * dir, cy + 2.0f * sc, cx - 12.0f * sc * dir, cy + 10.0f * sc, 2.4f * sc, a * 0.52f);
    g_line(cx - 12.0f * sc * dir, cy + 9.0f * sc, cx - 13.0f * sc * dir, cy + 16.5f * sc, 2.2f * sc, a * 0.94f);
    g_line(cx - 7.0f * sc * dir, cy + 2.0f * sc, cx - 7.5f * sc * dir, cy + 10.0f * sc, 2.0f * sc, a * 0.42f);
    g_line(cx - 7.5f * sc * dir, cy + 9.0f * sc, cx - 8.0f * sc * dir, cy + 16.5f * sc, 2.0f * sc, a * 0.75f);
    g_line(cx - 15.0f * sc * dir, cy + 0.5f * sc, cx - 23.5f * sc * dir, cy - 5.5f * sc + wag, 4.4f * sc, a * 0.58f);
    g_line(cx - 15.0f * sc * dir, cy - 0.5f * sc, cx - 24.5f * sc * dir, cy - 7.0f * sc + wag, 2.0f * sc, a * 0.94f);
    g_line(cx - 18.0f * sc * dir, cy + 2.2f * sc, cx - 24.0f * sc * dir, cy - 2.5f * sc + wag, 1.5f * sc, a * 0.78f);
}

static SMALL APART void draw_welcome_a1(void)
{
    f32 t = welcome_t;
    g_mode(G_MAX);
    g_dim(1.0f);
    wlc_volcanoes(t);
    wlc_pentagram(120.0f, 114.0f, 56.0f, t * 0.09f, 0.48f);
    wlc_eye(120.0f, 114.0f, 23.0f, 12.5f, sat(t * 1.4f), 0.92f);
    wlc_bobbi(38.0f, 148.0f, 1.05f, 1.0f, t, 0.95f);
    wlc_ripley(202.0f, 148.0f, 1.05f, -1.0f, t, 0.95f);
    fit_text(38.0f, 170.0f, "BOBBI", 7.2f, 46.0f, 0.72f);
    fit_text(202.0f, 170.0f, "RIPLEY", 7.2f, 52.0f, 0.72f);
    if (t >= 0.60f && t <= 0.80f) {
        g_mode(G_PAINT);
        g_rect(0.0f, 14.0f, 240.0f, 38.0f, 1.0f);
        fit_text(120.0f, 22.0f, "WELCOME TO HELL", 20.0f, 224.0f, 0.0f);
        g_mode(G_MAX);
    } else if (t > 0.80f) {
        g_mode(G_PAINT);
        g_rect(6.0f, 10.0f, 228.0f, 46.0f, 0.0f);
        g_mode(G_MAX);
        fit_text(120.0f, 14.0f, "WELCOME TO HELL", 20.0f, 222.0f, 1.0f);
        fit_text(120.0f, 40.0f, "BOB-OS V3", 11.0f, 180.0f, 0.80f);
    }
}

/* ---- 4-Slot Industrial CARTRIDGE BAY C (Mock C) -------------------------------------------- */
static SMALL int wlc_pop4(uint8_t m)
{
    return (m & 1) + ((m >> 1) & 1) + ((m >> 2) & 1) + ((m >> 3) & 1);
}

static SMALL APART void draw_cartridge_bay(void)
{
    static const char *const ACTS[4] = {"LOAD", "WRITE", "DELX2", "UNDO"};
    static const char *const KEYS[4] = {"PLAY", "SAVE", "BK8", "BK10"};
    int act = (slot_ops && slot_ops->active) ? iclamp(slot_ops->active(), 0, 3) : 0;
    int trash = (slot_ops && slot_ops->trash_origin) ? slot_ops->trash_origin() : -1;
    int busy = (slot_ops && slot_ops->busy) ? slot_ops->busy() : 0;
    H1SlotMeta cur_m;
    char buf[40], *d;
    f32 w22, hdr_sz, hdr_lw;
    int s, k;

    g_mode(G_MAX);
    g_dim(1.0f);

    /* Full chunky MASTER/PIP display weight CARTRIDGE BAY header across x=10..230 */
    w22 = g_text_w("CARTRIDGE BAY", 22.0f);
    hdr_sz = w22 > 220.0f ? 22.0f * (220.0f / w22) : 22.0f;
    hdr_lw = clampf(hdr_sz * (3.0f / 22.0f), 2.6f, 3.0f);
    g_text(10.0f, 8.0f + (22.0f - hdr_sz) * 0.4f, "CARTRIDGE BAY", hdr_sz, hdr_lw, 1.0f, 0);

    /* 4 Tall Tape-Reel Bays (y=38..118, r=14px; outline ONLY on focused slot) */
    cur_m.used = 0; cur_m.bpm = 0; cur_m.pat_mask = 0; cur_m.trk_cnt = 0; cur_m.name[0] = 0;
    for (s = 0; s < 4; s++) {
        H1SlotMeta m;
        f32 cx = 33.0f + (f32)s * 58.0f;
        f32 x = cx - 23.0f, y = 38.0f, w = 46.0f, h = 80.0f;
        f32 rcy = y + 42.0f;
        int is_act = (s == act), is_cur = (s == slot_cur), occ, np;
        m.used = 0; m.bpm = 0; m.pat_mask = 0; m.trk_cnt = 0; m.name[0] = 0;
        if (slot_ops && slot_ops->meta)
            slot_ops->meta(s, &m);
        if (is_cur)
            cur_m = m;
        occ = m.used != 0;
        np = wlc_pop4(m.pat_mask);
        if (occ && np == 0)
            np = 1;

        if (is_cur) {
            g_rect(x, y, w, h, 0.05f);
            wlc_box(x, y, w, h, 1.5f, 0.95f);
        }

        d = put_s(buf, "0");
        put_i(d, s + 1);
        fit_text(cx, y + 6.0f, buf, 12.0f, 38.0f, is_cur ? 1.0f : (occ ? 0.72f : 0.30f));

        g_ring(cx, rcy, 14.0f, 1.4f, occ ? 0.88f : 0.20f);
        g_disc(cx, rcy, 3.2f, occ ? 0.92f : 0.20f);
        if (occ) {
            f32 rot = is_act ? tsec * 0.45f : 0.08f * (f32)(s + 1);
            for (k = 0; k < 3; k++) {
                f32 ang = rot + (f32)k * 0.3333333f;
                g_line(cx + 4.5f * cos_turns(ang), rcy + 4.5f * sin_turns(ang),
                       cx + 12.8f * cos_turns(ang), rcy + 12.8f * sin_turns(ang), 1.5f, 0.90f);
            }
        }
        if (occ) { d = put_i(buf, np); put_s(d, "P"); }
        else put_s(buf, "--");
        fit_text(cx, y + 64.0f, buf, 8.0f, 38.0f, occ ? 0.72f : 0.26f);
    }

    /* Open Borderless Detail Section (y=126..192) */
    g_line(12.0f, 126.0f, 228.0f, 126.0f, 1.0f, 0.18f);
    d = put_s(buf, "SLOT 0");
    put_i(d, slot_cur + 1);
    g_text(12.0f, 134.0f, buf, 16.0f, 2.1f, 1.0f, 0);
    g_text(228.0f, 138.0f, slot_cur == act ? "ACTIVE" : (cur_m.used ? "READY" : "EMPTY"),
           9.5f, 1.25f, slot_cur == act ? 0.95f : 0.68f, 2);

    if (slot_save_hold) {
        f32 p = sat((f32)(now - slot_save_ms) / 800.0f);
        g_text(12.0f, 157.0f, "HOLD SAVE TO WRITE", 11.0f, 1.45f, 1.0f, 0);
        g_rect(12.0f, 178.0f, 216.0f, 8.0f, 0.16f);
        g_rect(12.0f, 178.0f, 216.0f * p, 8.0f, 1.0f);
    } else if (slot_del_arm == slot_cur) {
        d = put_s(buf, "DEL SLOT 0"); d = put_i(d, slot_cur + 1); put_s(d, "? PRESS BK8");
        g_text(12.0f, 157.0f, buf, 11.0f, 1.45f, 1.0f, 0);
        g_text(12.0f, 178.0f, "MOVES TO FLASH TRASH", 8.5f, 1.1f, 0.72f, 0);
    } else if (cur_m.used) {
        if (cur_m.name[0]) put_s(buf, cur_m.name);
        else { d = put_s(buf, "SONG 0"); put_i(d, slot_cur + 1); }
        g_text(12.0f, 157.0f, buf, 13.0f, 1.65f, 0.90f, 0);
        d = buf;
        if (cur_m.bpm) { d = put_i(d, cur_m.bpm); d = put_s(d, " BPM  "); }
        d = put_i(d, wlc_pop4(cur_m.pat_mask) ? wlc_pop4(cur_m.pat_mask) : 1);
        put_s(d, opt[OPT_LAYOUT] ? " PATS  6T" : " PATS  8T");
        g_text(12.0f, 178.0f, buf, 8.5f, 1.1f, 0.60f, 0);
        g_text(228.0f, 178.0f, busy ? "SAVING" : trash >= 0 ? "UNDO OK" : "4 SLOTS",
               8.5f, 1.15f, trash >= 0 ? 0.88f : 0.45f, 2);
    } else {
        static const char *const VIBE[4] = {"NEW: TECHNO", "NEW: RAVE", "NEW: DUB HYPNO", "NEW: HIP-HOP"};
        g_text(12.0f, 157.0f, VIBE[slot_cur & 3], 12.0f, 1.55f, 0.72f, 0);
        g_text(12.0f, 178.0f, "PLAY TO START KIT", 8.5f, 1.1f, 0.50f, 0);
        g_text(228.0f, 178.0f, busy ? "SAVING" : trash >= 0 ? "UNDO OK" : "4 SLOTS",
               8.5f, 1.15f, trash >= 0 ? 0.88f : 0.45f, 2);
    }

    /* Unboxed Bottom Action Strip (y=198..233) */
    g_line(12.0f, 198.0f, 228.0f, 198.0f, 1.0f, 0.20f);
    for (k = 0; k < 4; k++) {
        f32 cx = 30.0f + (f32)k * 60.0f;
        int dim_undo = (k == 3 && trash < 0);
        int hi = (k == 0) || (k == 2 && slot_del_arm == slot_cur);
        if (hi)
            g_line(cx - 8.0f, 198.0f, cx + 8.0f, 198.0f, 2.2f, 0.95f);
        fit_text(cx, 206.0f, ACTS[k], 10.0f, 44.0f, dim_undo ? 0.35f : (hi ? 1.0f : 0.86f));
        fit_text(cx, 223.0f, KEYS[k], 8.5f, 44.0f, dim_undo ? 0.28f : 0.54f);
    }
}
