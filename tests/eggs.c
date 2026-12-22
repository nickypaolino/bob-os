/* The Easter eggs are gone (owner decision 2026-12-16: the KOI chord crackle and the TILT rumble were the eggs' sound
 * cues, fired from the picture code). Each way of playing that used to set one off is worked here, and no cue may
 * start. Run by tests/run_tests.sh: the core alone, its keys worked as a hand would.
 *
 * A cue sounds and ends, and one that does not exist is nothing. Each hidden thing comes out for the way
 * of playing that is its own, once, and is ready again only after a pause. A loop that plays the same
 * notes back sets nothing off. */
#include <stdio.h>
#include <stdint.h>
#include "../core/internal.h"
#include "../core/h1.h"

static uint32_t ms;
static int fails, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)

static int32_t peak;
static void go(int msec)                         /* the sound and the frames, as the device runs them */
{
    static int32_t out[512];
    int blocks = msec * 441 / 2560 + 1, i, j;
    for (i = 0; i < blocks; i++) {
        h1_render(out, 256);
        for (j = 0; j < 512; j += 2) {
            int32_t a = out[j] < 0 ? -out[j] : out[j];
            if (a > peak) peak = a;
        }
        if (i % 3 == 0)
            h1_frame(ms += 17);
    }
}
static void tap(int b) { h1_button(b, 1); go(40); h1_button(b, 0); go(40); }
static void key(int k, int down_ms, int up_ms) { h1_key(k, 1); go(down_ms); h1_key(k, 0); go(up_ms); }
static void inst(int i) { h1_button(H1_BTN_EDIT, 1); h1_encoder(H1_ENC_PRESET, i - h1_instrument()); h1_button(H1_BTN_EDIT, 0); go(600); }
enum { COZY, ORBIT, KOI, HAUNT, TIDE, PIP, BONK, URCHIN, TWANG, LAVA, KNOT, INK, TURBO, TILT, PLUNK };

static void run_up(void)                         /* eight notes, each higher than the last */
{
    static const int K[8] = {0, 2, 4, 5, 7, 9, 11, 12};
    int i;
    for (i = 0; i < 8; i++)
        key(K[i], 90, 20);
}

int main(void)
{
    int i;
    h1_init(44100);
    go(200);
    CHECK(!EGGS_ON, "the eggs are off (compiled out)");
    inst(PIP); run_up(); go(300);                 /* eight notes up */
    inst(ORBIT); h1_key(5, 1); go(7000); h1_key(5, 0); go(300);   /* one note held a long time */
    inst(KOI);                                    /* five and eight notes down at once */
    for (i = 0; i < 8; i++) h1_key(2 * i, 1);
    go(3000);
    for (i = 0; i < 8; i++) h1_key(2 * i, 0);
    go(300);
    inst(HAUNT);                                  /* a tritone held */
    h1_key(0, 1); h1_key(6, 1); go(3000); h1_key(0, 0); h1_key(6, 0); go(300);
    inst(TILT);                                   /* hammered */
    for (i = 0; i < 40; i++) {
        h1_key(7, 1); h1_key(9, 1); h1_key(11, 1); h1_key(0, 1); go(30);
        h1_key(7, 0); h1_key(9, 0); h1_key(11, 0); h1_key(0, 0); go(20);
    }
    inst(TURBO); for (i = 0; i < 60; i++) key(i % 8, 30, 30);   /* a dozen notes a second */
    CHECK(eng_cues() == 0, "no egg cue started in any of them");
    printf("eggs: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
