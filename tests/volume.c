/* BOB-OS V08 track volume, smooth perceptual taper, clickless gain ramp, and MASTER pickup test.
 * Run by tests/run_tests.sh: the core alone, its panel worked as a hand would. */
#define _POSIX_C_SOURCE 200809L
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/h1.h"
#include "../app/pot.h"

static uint32_t ms;
static int fails, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)

typedef struct Heard { double energy; int32_t peak, jump; uint32_t n; } Heard;
static Heard heard;
static int32_t last_l;

static void go(int msec)
{
    static int32_t out[512];
    int blocks = msec * 441 / 2560 + 1, i, j;
    for (i = 0; i < blocks; i++) {
        h1_render(out, 256);
        for (j = 0; j < 512; j += 2) {
            int32_t s = out[j], a = s < 0 ? -s : s, d = s > last_l ? s - last_l : last_l - s;
            heard.energy += (double)s * (double)s;
            if (a > heard.peak) heard.peak = a;
            if (d > heard.jump) heard.jump = d;
            last_l = s;
            heard.n++;
        }
        if (i % 3 == 0)
            h1_frame(ms += 17);
    }
}
static void listen(void)
{
    heard.energy = 0.0;
    heard.peak = heard.jump = 0;
    heard.n = 0;
}
static void tap(int b) { h1_button(b, 1); go(40); h1_button(b, 0); go(40); }
static int vol(void) { return seq_live_pat(0)->trk[st.active_trk & 7u].level; }
static int tempo(void) { return st.glo[0]; }

static void turn(int clicks)
{
    int i, d = clicks < 0 ? -1 : 1, n = clicks < 0 ? -clicks : clicks;
    h1_button(H1_BTN_EDIT, 1);
    go(30);
    for (i = 0; i < n; i++) {
        h1_encoder(H1_ENC_SELECT, d);
        go(110);
    }
    h1_button(H1_BTN_EDIT, 0);
    go(40);
}
static void set_vol(int v)
{
    h1_button(H1_BTN_EDIT, 1);
    go(20);
    h1_control_set(H1_ENC_SELECT, v);
    go(20);
    h1_button(H1_BTN_EDIT, 0);
    go(40);
}

enum { T_CHORD, T_TURNED };
static void set_vol_now(int v)
{
    h1_button(H1_BTN_EDIT, 1);
    h1_control_set(H1_ENC_SELECT, v);
    h1_button(H1_BTN_EDIT, 0);
}
static Heard take(int kind, int i, int v)
{
    h1_init(44100);
    ms = 0;
    last_l = 0;
    h1_button(H1_BTN_EDIT, 1);
    h1_control_set(H1_ENC_PRESET, i);
    h1_button(H1_BTN_EDIT, 0);
    if (kind != T_TURNED)
        set_vol_now(v);
    go(300);
    if (kind == T_CHORD) {
        listen();
        h1_key(4, 1); h1_key(9, 1); h1_key(12, 1);
        go(1200);
        h1_key(4, 0); h1_key(9, 0); h1_key(12, 0);
        go(800);
    } else if (kind == T_TURNED) {
        /* Cut volume at 60 ms while even short drum hits (HH-METL/BD-ANLG) are still ringing */
        h1_key(4, 1); h1_key(9, 1); h1_key(12, 1);
        go(60);
        listen();
        if (v < 100)
            set_vol_now(v);
        go(400);
        h1_key(4, 0); h1_key(9, 0); h1_key(12, 0);
    }
    return heard;
}
static Heard taken(int kind, int i, int v)
{
    int fd[2];
    Heard h;
    pid_t pid;
    fflush(stdout);
    if (pipe(fd) != 0 || (pid = fork()) < 0) {
        printf("FAIL: no process for a take\n");
        exit(1);
    }
    if (pid == 0) {
        h = take(kind, i, v);
        _exit(write(fd[1], &h, sizeof h) == (ssize_t)sizeof h ? 0 : 1);
    }
    close(fd[1]);
    if (read(fd[0], &h, sizeof h) != (ssize_t)sizeof h) {
        printf("FAIL: a take did not come back\n");
        exit(1);
    }
    close(fd[0]);
    waitpid(pid, 0, 0);
    return h;
}

int main(void)
{
    int i, lo = -1, hi = -1, t0, hud0, quiet = 0;
    const char *name = 0;

    /* ---- Audio listening suite across ALL 9 V08 machines ---- */
    for (i = 0; i < NINST; i++) {
        Heard full = taken(T_CHORD, i, 100), half = taken(T_CHORD, i, 50), none = taken(T_CHORD, i, 0);
        double ratio = full.energy > 0.0 ? half.energy / full.energy : 0.0;
        CHECK(full.peak > 20000, "a machine at full is heard");
        /* 50 uses smooth perceptual taper v*(0.45 + 0.55*v) = 0.3625 amplitude (~0.1314 energy) */
        CHECK(ratio > 0.1314 * 0.5 && ratio < 0.1314 * 1.6, "at 50 it tracks the smooth volume taper");
        CHECK(none.peak == 0, "at nothing it is silent");
        if (!(ratio > 0.1314 * 0.5 && ratio < 0.1314 * 1.6) || none.peak != 0)
            printf("  %s: full %.3g, half %.3g (ratio %.4f), peak at nothing %d\n", insts[i]->name, full.energy, half.energy,
                   ratio, (int)none.peak);
    }
    for (i = 0; i < NINST; i++) {
        Heard steady = taken(T_TURNED, i, 100), cut = taken(T_TURNED, i, 0);
        CHECK(cut.jump <= steady.jump + steady.jump / 4 + 2000, "full to nothing at a stroke does not click");
        if (cut.jump > steady.jump + steady.jump / 4 + 2000)
            printf("  %s: largest step %d held, %d turned down\n", insts[i]->name, (int)steady.jump, (int)cut.jump);
        quiet += cut.energy < steady.energy;
    }
    CHECK(quiet == NINST, "and turned down under the hand, every machine is quieter");

    h1_init(44100);
    go(100);

    /* ---- As it comes ---- */
    for (i = 0; i < NINST; i++)
        CHECK(h1_instrument_volume(i) == (i == h1_instrument() ? 82 : 100), "a new h1: active track machine at 82, unvisited slots 100");
    CHECK(h1_volume_ring() == 0, "a new h1: no ring");

    /* ---- MASTER: the ring, GLOBAL ---- */
    h1_master(500);
    go(60);
    CHECK(h1_volume_ring() == 0, "MASTER's first reading shows nothing");
    h1_master(700);
    go(60);
    CHECK(h1_volume_ring() == 1, "MASTER turned: the ring, GLOBAL");
    go(1500);
    CHECK(h1_volume_ring() == 0, "the ring goes when MASTER is left alone");
    h1_master(704);
    go(60);
    CHECK(h1_volume_ring() == 0, "MASTER's own unrest does not bring the ring up");

    /* ---- V08: OLED dashboard always shows 4-knob strip; EDIT tap on HOME never latches dead HUD/EDIT LED ---- */
    hud0 = st.hud;
    h1_button(H1_BTN_EDIT, 1);
    go(60);
    CHECK(st.hud == hud0, "EDIT down: nothing yet");
    h1_button(H1_BTN_EDIT, 0);
    go(40);
    CHECK(st.hud == 0, "EDIT tapped on HOME: does not latch dead HUD or EDIT LED");
    CHECK(h1_volume_ring() == 0, "EDIT tapped: no ring");
    tap(H1_BTN_EDIT);
    CHECK(st.hud == 0, "EDIT tapped again: stays clean");
    CHECK(h1_global_volume() == -1, "EDIT let go without MASTER turned: global follows the knob");

    h1_button(H1_BTN_EDIT, 1);
    go(500);
    CHECK(h1_volume_ring() == 0, "V08 Veto Wall: EDIT held does NOT cover OLED with giant RING_INST");
    CHECK(h1_global_volume() == 704, "EDIT held, MASTER not turned: global held where knob stands");
    i = vol();
    h1_master(708);
    go(60);
    CHECK(h1_global_volume() == 704 && vol() == i, "nudge under EDIT moves neither global nor track volume");
    h1_master(704);
    h1_master(300);
    go(60);
    CHECK(h1_volume_ring() == 0 && strstr(h1_toast_now(), "VOL") != 0, "EDIT + MASTER uses crisp Zone-2 VOL toast");
    CHECK(vol() == 29, "EDIT + MASTER: track volume follows knob");
    CHECK(h1_global_volume() == 704, "EDIT + MASTER: global stays where knob was");
    h1_master(0); go(60); CHECK(vol() == 0, "EDIT + MASTER: bottom is 0");
    h1_master(8); go(60); CHECK(vol() == 0, "EDIT + MASTER: near-bottom is 0");
    h1_master(990); go(60); CHECK(vol() == 100, "EDIT + MASTER: near-top is 100");
    h1_master(1000); go(60); CHECK(vol() == 100 && h1_global_volume() == 704, "EDIT + MASTER: top is 100, global held");
    h1_button(H1_BTN_EDIT, 0);
    go(40);
    CHECK(st.hud == hud0, "EDIT held is not a tap");

    /* ---- SELECT universal track volume everywhere (HOME + pages) ---- */
    t0 = tempo();
    turn(-10);
    CHECK(vol() == 90, "EDIT + SELECT: ten clicks down is 90");
    CHECK(tempo() == t0, "EDIT + SELECT leaves tempo alone");
    CHECK(st.hud == hud0, "EDIT + SELECT is not a tap of EDIT");
    CHECK(h1_state_dirty() || (go(1600), h1_state_dirty()), "volume changed marks state dirty");
    turn(4);
    CHECK(vol() == 94, "four up is 94");
    h1_encoder(H1_ENC_SELECT, -1);
    go(40);
    CHECK(vol() == 93 && h1_page() == PG_HOME && tempo() == t0, "HOME SELECT adjusts track volume directly (D4)");
    tap(H1_BTN_FX); go(10);
    h1_control(H1_ENC_SELECT, &lo, &hi, &name, 0);
    CHECK(name && !strcmp(name, "TRACK VOL"), "on PUMP: SELECT is TRACK VOL");
    h1_encoder(H1_ENC_SELECT, -3); go(20);
    CHECK(vol() == 90 && ui_seq_mode() == UISQ_SIDE, "on PUMP: SELECT adjusts volume and stays on page");
    tap(H1_BTN_HOME);

    /* ---- Clamping & slider control ---- */
    set_vol(37);
    CHECK(vol() == 37 && h1_control(H1_ENC_SELECT, 0, 0, 0, 0) == 37, "slider sets track volume cleanly");
    CHECK(seq_live_pat(0)->trk[1].level == 82, "other tracks remain at their kit mix level");

    /* ---- GLO -> RST -> ALL (3s SAVE hold) restores all tracks to 100% ---- */
    {
        int g;
        for (g = 0; g < 5; g++) tap(H1_BTN_GLO);
        h1_encoder(H1_ENC_K1, 3);                /* ALL */
        tap(H1_BTN_SAVE);
        CHECK(vol() == 37, "RESET ALL: quick SAVE tap blocked");
        h1_button(H1_BTN_SAVE, 1); go(2000); h1_button(H1_BTN_SAVE, 0); go(60);
        CHECK(vol() == 37, "RESET ALL: 2s SAVE hold blocked");
        h1_button(H1_BTN_SAVE, 1); go(3200); h1_button(H1_BTN_SAVE, 0); go(60);
        tap(H1_BTN_HOME);
    }
    CHECK(vol() == 82, "RESET ALL + 3s SAVE hold restores track volume to factory kit level");

    /* ---- MASTER's place from the pot (app/pot.h): it stops with the knob ---- */
    {
        static const int TO[7] = {0, 4092, 1200, 1400, 1380, 2600, 0};
        uint32_t rnd = 7u, at = 0u, first;
        int stop, k, still = 1, near_ = 1, up = 1, raw = 2000;
        Pot q = {0};
        at = pot_step(&q, raw);
        CHECK(at > 1980 && at < 2020, "the pot's first reading is taken as it is");
        for (stop = 0; stop < 7; stop++) {
            uint32_t before;
            int from = raw;
            for (k = 1; k <= 12; k++) {          /* a turn of 0.4 s, with 3 steps of the converter's unrest either way */
                before = at;
                raw = from + (TO[stop] - from) * k / 12;
                rnd = rnd * 1664525u + 1013904223u;
                at = pot_step(&q, iclamp(raw + ((int)(rnd >> 16) % 7 - 3) * 4, 0, 4092));
                if (TO[stop] - from > 400 && at < before) up = 0;
            }
            for (k = 0; k < 2; k++) { rnd = rnd * 1664525u + 1013904223u; at = pot_step(&q, iclamp(raw + ((int)(rnd >> 16) % 7 - 3) * 4, 0, 4092)); }
            first = at;
            if (abs((int)at - raw) > 41) near_ = 0;         /* 1 % */
            for (k = 0; k < 3000; k++) {
                rnd = rnd * 1664525u + 1013904223u;
                at = pot_step(&q, iclamp(raw + ((int)(rnd >> 16) % 7 - 3) * 4, 0, 4092));
                if (abs((int)at - (int)first) > 16) still = 0;      /* 0.4 %, with this much unrest */
            }
            first = at;
            for (k = 0; k < 3000; k++) {
                rnd = rnd * 1664525u + 1013904223u;
                at = pot_step(&q, iclamp(raw + ((int)(rnd >> 16) % 7 - 3) * 4, 0, 4092));
                if (at != first) still = 0;
            }
        }
        CHECK(still, "the knob let go: MASTER stands still two frames later, for good");
        CHECK(near_, "and where the knob is");
        CHECK(up, "a turn up never steps back");
        for (k = 0; k < 4; k++) at = pot_step(&q, 0);
        CHECK(at == 0u, "all the way down is 0");
        first = pot_step(&q, 4092); CHECK(first == 0u, "one wild reading does nothing");
        CHECK(pot_step(&q, 0) == 0u, "nor after it");
        for (k = 0; k < 4; k++) at = pot_step(&q, 4092);
        CHECK(at == 4096u, "all the way up is the top");
    }

    /* ---- MASTER pickup after EDIT + MASTER ---- */
    h1_init(44100);
    go(100);
    h1_master(600); go(60);
    h1_master(600);
    hud0 = st.hud;
    h1_button(H1_BTN_EDIT, 1);
    h1_master(900);
    CHECK(vol() == 91 && h1_global_volume() == 600, "EDIT + MASTER at once sets track volume and holds global");
    h1_button(H1_BTN_EDIT, 0); go(40);
    CHECK(st.hud == hud0, "EDIT + MASTER is not a tap of EDIT");
    go(1500);
    h1_master(904); go(60);
    CHECK(h1_global_volume() == 600 && h1_volume_ring() == 0, "knob unrest does not pick up or show ring");
    h1_master(950); go(60);
    CHECK(h1_global_volume() == 600 && vol() == 91 && h1_volume_ring() == 1, "moving away keeps global held and shows GLOBAL ring");
    h1_master(700); go(60);
    CHECK(h1_global_volume() == 600, "moving towards: not picked up yet");
    h1_master(560); go(60);
    CHECK(h1_global_volume() == -1 && vol() == 91, "crossing held value picks up global cleanly");
    h1_master(300); go(60);
    CHECK(h1_global_volume() == -1 && h1_volume_ring() == 1, "continues following global");

    h1_init(44100);
    CHECK(h1_global_volume() == -1, "a new h1 follows the knob");

    printf("volume: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
