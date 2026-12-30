/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 *
 * Three reverbs out of Elixir (dmajka/elixir, GPL-3.0; commit in THIRD_PARTY_NOTICES.md), firmware/src/reverb.c: SPRING,
 * HALL and PLATE. PLATE is Clouds' (Mutable Instruments, Emilie Gillet, MIT: MIT-Clouds.txt). Theirs, comments and all,
 * but for this: the block is 32 samples, not 64 (the file is written for either); ROOM, LOFI, the held tail (SPACE) and
 * the bus around them are left out; the memory is the caller's (elx_mem), so another reverb can have it; the sine is a
 * quarter of their table, and the soft clip's table ends where SPRING's input does. The same numbers:
 * tests/reverb/run.sh compares each with the untouched file, sample for sample. */
#pragma once
#include <stdint.h>
#ifndef ELX_SMALL                                /* (bobOS: a function built for size) */
#define ELX_SMALL
#endif
#ifndef ELX_RAM
#define ELX_RAM
#define ELX_POOL
#define ELX_HOT
#endif
#define ELX_INL static inline __attribute__((always_inline))
#define BLOCK 32u
#define FS 44100
#define FM1_OPAQUE(x) __asm__ volatile ("" : "+r"(x))
#define space_on 0

/* ---- out of dsp.c and its tables (tools/gen_tables.py, rings_tables.h RG_SINE) ---- */
ELX_INL int32_t clamp32(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
ELX_INL int32_t elx_iabs(int32_t v) { return v < 0 ? -v : v; }
ELX_INL int32_t mulq15(int32_t a, int32_t b) { return (a * b) >> 15; }
/* m / 2^sh rounded towards zero (a product that feeds back must not floor: a loop of floors holds an offset and a
 * little noise for ever) */
ELX_INL int32_t sh_tz(int32_t m, uint32_t sh) { return (m + ((m >> 31) & ((1 << sh) - 1))) >> sh; }
ELX_INL int32_t sh_rn(int32_t m, uint32_t sh) { return (m + (1 << (sh - 1u))) >> sh; }   /* (to nearest: PLATE's tail) */

/* sin(2 pi i / 4096), x 32767: its first quarter */
static const int16_t ELX_SINE[1025] ELX_HOT = {
    0, 50, 101, 151, 201, 251, 302, 352, 402, 452, 503, 553, 603, 653, 704, 754, 804, 854, 905, 955, 1005, 1055, 1106,
    1156, 1206, 1256, 1307, 1357, 1407, 1457, 1507, 1558, 1608, 1658, 1708, 1758, 1809, 1859, 1909, 1959, 2009, 2059,
    2110, 2160, 2210, 2260, 2310, 2360, 2410, 2461, 2511, 2561, 2611, 2661, 2711, 2761, 2811, 2861, 2911, 2962, 3012,
    3062, 3112, 3162, 3212, 3262, 3312, 3362, 3412, 3462, 3512, 3562, 3612, 3662, 3712, 3761, 3811, 3861, 3911, 3961,
    4011, 4061, 4111, 4161, 4210, 4260, 4310, 4360, 4410, 4460, 4509, 4559, 4609, 4659, 4708, 4758, 4808, 4858, 4907,
    4957, 5007, 5056, 5106, 5156, 5205, 5255, 5305, 5354, 5404, 5453, 5503, 5552, 5602, 5651, 5701, 5750, 5800, 5849,
    5899, 5948, 5998, 6047, 6096, 6146, 6195, 6245, 6294, 6343, 6393, 6442, 6491, 6540, 6590, 6639, 6688, 6737, 6786,
    6836, 6885, 6934, 6983, 7032, 7081, 7130, 7179, 7228, 7277, 7326, 7375, 7424, 7473, 7522, 7571, 7620, 7669, 7718,
    7767, 7815, 7864, 7913, 7962, 8010, 8059, 8108, 8157, 8205, 8254, 8303, 8351, 8400, 8448, 8497, 8545, 8594, 8642,
    8691, 8739, 8788, 8836, 8885, 8933, 8981, 9030, 9078, 9126, 9175, 9223, 9271, 9319, 9367, 9416, 9464, 9512, 9560,
    9608, 9656, 9704, 9752, 9800, 9848, 9896, 9944, 9992, 10039, 10087, 10135, 10183, 10231, 10278, 10326, 10374,
    10421, 10469, 10517, 10564, 10612, 10659, 10707, 10754, 10802, 10849, 10897, 10944, 10992, 11039, 11086, 11133,
    11181, 11228, 11275, 11322, 11370, 11417, 11464, 11511, 11558, 11605, 11652, 11699, 11746, 11793, 11840, 11886,
    11933, 11980, 12027, 12074, 12120, 12167, 12214, 12260, 12307, 12353, 12400, 12446, 12493, 12539, 12586, 12632,
    12679, 12725, 12771, 12817, 12864, 12910, 12956, 13002, 13048, 13094, 13141, 13187, 13233, 13279, 13324, 13370,
    13416, 13462, 13508, 13554, 13599, 13645, 13691, 13736, 13782, 13828, 13873, 13919, 13964, 14010, 14055, 14101,
    14146, 14191, 14236, 14282, 14327, 14372, 14417, 14462, 14507, 14553, 14598, 14643, 14688, 14732, 14777, 14822,
    14867, 14912, 14956, 15001, 15046, 15090, 15135, 15180, 15224, 15269, 15313, 15358, 15402, 15446, 15491, 15535,
    15579, 15623, 15667, 15712, 15756, 15800, 15844, 15888, 15932, 15976, 16019, 16063, 16107, 16151, 16195, 16238,
    16282, 16325, 16369, 16413, 16456, 16499, 16543, 16586, 16630, 16673, 16716, 16759, 16802, 16846, 16889, 16932,
    16975, 17018, 17061, 17104, 17146, 17189, 17232, 17275, 17317, 17360, 17403, 17445, 17488, 17530, 17573, 17615,
    17657, 17700, 17742, 17784, 17827, 17869, 17911, 17953, 17995, 18037, 18079, 18121, 18163, 18204, 18246, 18288,
    18330, 18371, 18413, 18454, 18496, 18537, 18579, 18620, 18661, 18703, 18744, 18785, 18826, 18868, 18909, 18950,
    18991, 19032, 19072, 19113, 19154, 19195, 19236, 19276, 19317, 19357, 19398, 19438, 19479, 19519, 19560, 19600,
    19640, 19680, 19721, 19761, 19801, 19841, 19881, 19921, 19961, 20000, 20040, 20080, 20120, 20159, 20199, 20238,
    20278, 20317, 20357, 20396, 20436, 20475, 20514, 20553, 20592, 20631, 20670, 20709, 20748, 20787, 20826, 20865,
    20904, 20942, 20981, 21019, 21058, 21096, 21135, 21173, 21212, 21250, 21288, 21326, 21364, 21403, 21441, 21479,
    21516, 21554, 21592, 21630, 21668, 21705, 21743, 21781, 21818, 21856, 21893, 21930, 21968, 22005, 22042, 22079,
    22116, 22154, 22191, 22227, 22264, 22301, 22338, 22375, 22411, 22448, 22485, 22521, 22558, 22594, 22631, 22667,
    22703, 22739, 22776, 22812, 22848, 22884, 22920, 22956, 22991, 23027, 23063, 23099, 23134, 23170, 23205, 23241,
    23276, 23311, 23347, 23382, 23417, 23452, 23487, 23522, 23557, 23592, 23627, 23662, 23697, 23731, 23766, 23801,
    23835, 23870, 23904, 23938, 23973, 24007, 24041, 24075, 24109, 24143, 24177, 24211, 24245, 24279, 24312, 24346,
    24380, 24413, 24447, 24480, 24514, 24547, 24580, 24613, 24647, 24680, 24713, 24746, 24779, 24811, 24844, 24877,
    24910, 24942, 24975, 25007, 25040, 25072, 25105, 25137, 25169, 25201, 25233, 25265, 25297, 25329, 25361, 25393,
    25425, 25456, 25488, 25519, 25551, 25582, 25614, 25645, 25676, 25708, 25739, 25770, 25801, 25832, 25863, 25893,
    25924, 25955, 25986, 26016, 26047, 26077, 26108, 26138, 26168, 26198, 26229, 26259, 26289, 26319, 26349, 26378,
    26408, 26438, 26468, 26497, 26527, 26556, 26586, 26615, 26644, 26674, 26703, 26732, 26761, 26790, 26819, 26848,
    26876, 26905, 26934, 26962, 26991, 27019, 27048, 27076, 27104, 27133, 27161, 27189, 27217, 27245, 27273, 27300,
    27328, 27356, 27384, 27411, 27439, 27466, 27493, 27521, 27548, 27575, 27602, 27629, 27656, 27683, 27710, 27737,
    27764, 27790, 27817, 27843, 27870, 27896, 27923, 27949, 27975, 28001, 28027, 28053, 28079, 28105, 28131, 28157,
    28182, 28208, 28234, 28259, 28284, 28310, 28335, 28360, 28385, 28411, 28436, 28460, 28485, 28510, 28535, 28560,
    28584, 28609, 28633, 28658, 28682, 28706, 28730, 28755, 28779, 28803, 28827, 28850, 28874, 28898, 28922, 28945,
    28969, 28992, 29016, 29039, 29062, 29085, 29108, 29131, 29154, 29177, 29200, 29223, 29246, 29268, 29291, 29313,
    29336, 29358, 29380, 29403, 29425, 29447, 29469, 29491, 29513, 29534, 29556, 29578, 29599, 29621, 29642, 29664,
    29685, 29706, 29728, 29749, 29770, 29791, 29812, 29832, 29853, 29874, 29894, 29915, 29936, 29956, 29976, 29997,
    30017, 30037, 30057, 30077, 30097, 30117, 30136, 30156, 30176, 30195, 30215, 30234, 30253, 30273, 30292, 30311,
    30330, 30349, 30368, 30387, 30406, 30424, 30443, 30462, 30480, 30498, 30517, 30535, 30553, 30571, 30589, 30607,
    30625, 30643, 30661, 30679, 30696, 30714, 30731, 30749, 30766, 30783, 30800, 30818, 30835, 30852, 30868, 30885,
    30902, 30919, 30935, 30952, 30968, 30985, 31001, 31017, 31033, 31050, 31066, 31082, 31097, 31113, 31129, 31145,
    31160, 31176, 31191, 31206, 31222, 31237, 31252, 31267, 31282, 31297, 31312, 31327, 31341, 31356, 31371, 31385,
    31400, 31414, 31428, 31442, 31456, 31470, 31484, 31498, 31512, 31526, 31539, 31553, 31567, 31580, 31593, 31607,
    31620, 31633, 31646, 31659, 31672, 31685, 31698, 31710, 31723, 31736, 31748, 31760, 31773, 31785, 31797, 31809,
    31821, 31833, 31845, 31857, 31869, 31880, 31892, 31903, 31915, 31926, 31937, 31949, 31960, 31971, 31982, 31993,
    32004, 32014, 32025, 32036, 32046, 32057, 32067, 32077, 32087, 32098, 32108, 32118, 32128, 32137, 32147, 32157,
    32166, 32176, 32185, 32195, 32204, 32213, 32223, 32232, 32241, 32250, 32258, 32267, 32276, 32285, 32293, 32302,
    32310, 32318, 32327, 32335, 32343, 32351, 32359, 32367, 32375, 32382, 32390, 32397, 32405, 32412, 32420, 32427,
    32434, 32441, 32448, 32455, 32462, 32469, 32476, 32482, 32489, 32495, 32502, 32508, 32514, 32521, 32527, 32533,
    32539, 32545, 32550, 32556, 32562, 32567, 32573, 32578, 32584, 32589, 32594, 32599, 32604, 32609, 32614, 32619,
    32624, 32628, 32633, 32637, 32642, 32646, 32650, 32655, 32659, 32663, 32667, 32671, 32674, 32678, 32682, 32685,
    32689, 32692, 32696, 32699, 32702, 32705, 32708, 32711, 32714, 32717, 32720, 32722, 32725, 32728, 32730, 32732,
    32735, 32737, 32739, 32741, 32743, 32745, 32747, 32748, 32750, 32752, 32753, 32755, 32756, 32757, 32758, 32759,
    32760, 32761, 32762, 32763, 32764, 32765, 32765, 32766, 32766, 32766, 32767, 32767, 32767, 32767,
};
ELX_INL int32_t elx_sin(uint32_t i)
{
    const uint32_t q = i & 1023u;
    switch (i >> 10 & 3u) {
    case 0:  return ELX_SINE[q];
    case 1:  return ELX_SINE[1024u - q];
    case 2:  return -ELX_SINE[q];
    default: return -ELX_SINE[1024u - q];
    }
}
static __attribute__((noinline)) ELX_RAM int32_t sine_at(uint32_t ph)      /* 4096-point table, 20-bit fraction */
{
    uint32_t i = ph >> 20, f = (ph >> 5) & 0x7FFFu;
    int32_t a, b;
    i = (i + 3072u) & 4095u;                         /* (1.0: RG_SINE, sin, a 3/4 cycle on: the LXR's -cos) */
    a = elx_sin(i);
    b = elx_sin(i + 1u);
    return a + (((b - a) * (int32_t)f) >> 15);
}
/* softClipTwo(x) for x = i / 32, Q16; odd (to x = 6: SPRING's dwell) */
static const int32_t SOFTCLIP[194] ELX_HOT = {
    0, 2048, 4095, 6140, 8181, 10219, 12252, 14279, 16299, 18311, 20315, 22309, 24292, 26264, 28223, 30170, 32102,
    34020, 35922, 37808, 39677, 41528, 43361, 45176, 46971, 48746, 50500, 52233, 53945, 55635, 57303, 58948, 60571,
    62170, 63745, 65297, 66824, 68328, 69807, 71262, 72692, 74098, 75479, 76836, 78168, 79475, 80758, 82016, 83250,
    84460, 85646, 86807, 87945, 89059, 90150, 91218, 92262, 93284, 94284, 95261, 96216, 97150, 98062, 98953, 99824,
    100674, 101503, 102313, 103104, 103875, 104627, 105361, 106077, 106774, 107455, 108118, 108764, 109393, 110007,
    110604, 111186, 111753, 112305, 112842, 113365, 113874, 114370, 114852, 115321, 115777, 116221, 116653, 117073,
    117481, 117878, 118264, 118640, 119005, 119359, 119704, 120039, 120365, 120681, 120989, 121287, 121578, 121860,
    122133, 122399, 122658, 122909, 123152, 123389, 123619, 123842, 124058, 124269, 124473, 124671, 124864, 125050,
    125232, 125408, 125578, 125744, 125905, 126061, 126213, 126360, 126503, 126641, 126775, 126906, 127032, 127155,
    127274, 127390, 127502, 127611, 127716, 127819, 127918, 128014, 128108, 128199, 128287, 128372, 128455, 128535,
    128613, 128689, 128763, 128834, 128903, 128970, 129035, 129098, 129159, 129219, 129276, 129332, 129387, 129439,
    129491, 129540, 129588, 129635, 129681, 129725, 129767, 129809, 129849, 129889, 129927, 129963, 129999, 130034,
    130068, 130101, 130133, 130164, 130194, 130224, 130252, 130280, 130307, 130333, 130359, 130383, 130408, 130431,
    130454, 130476, 130498,
};
ELX_INL int32_t softclip_in(int32_t v, int32_t drive)
{
    int32_t x = (v * 2 * drive) >> 12, a = x < 0 ? -x : x, r;
    uint32_t i, f;
    i = (uint32_t)a >> 11;
    f = (uint32_t)a & 2047u;
    r = SOFTCLIP[i] + (int32_t)(((int64_t)(SOFTCLIP[i + 1u] - SOFTCLIP[i]) * (int32_t)f) >> 11);
    return x < 0 ? -r : r;
}

/* ---- reverb.c ---- */
typedef struct {
    union {                          /* ROOM's combs; SPRING's loop (int32) */
        int16_t s[1116 + 1188 + 1277 + 1356];
        int32_t l[(1116 + 1188 + 1277 + 1356) / 2];
    } cu;
    union {                          /* ROOM's allpasses; SPRING's allpass chain (int32: no clamps) */
        int16_t ap[556 + 441];
        int32_t sp[(556 + 441) / 2];
    } u;
    int16_t pl[1139 + 2350 + 1318 + 1146];           /* PLATE's D1A, DEL1, D2A, D2B; HALL's lines */
} elx_mem_t;
static elx_mem_t *elx_mem;                          /* the caller's: another reverb may have it */
#define rev_cu (elx_mem->cu)
#define rev_u (elx_mem->u)
#define pl_buf (elx_mem->pl)
#define rev_comb (rev_cu.s)
#define rev_ap (rev_u.ap)
static struct { uint8_t size, damp; } rv;            /* the parameters: SIZE, DAMP, 0..127 */

/* SPRING (type 1, 1.4: the drip): a dub spring tank, after Valimaki, Parker and Abel's model ("Parametric Spring
 * Reverberation Effect", JAES 2010) as Parker makes it cheaper ("Efficient Dispersion Generation Structures for
 * Spring Reverb Emulation", EURASIP 2011: its low chirps' loop at a quarter of the rate). A spring delays its high
 * frequencies more than its lows (dispersion, up to a transition near 5 kHz), so each echo arrives as a chirp, lows
 * first and sweeping up over tens of milliseconds, and every trip round the spring bends it more: the drip. Here,
 * at 11.025 kHz (fs / 4, blocks of SP_NQ): the send (low-passed, 1 2 3 4 3 2 1, every 4th sample) -> the dwell, a
 * soft clip driven hard (a tank's input is driven near saturation: drip grows with it) -> + the loop's return ->
 * a low cut (~110 Hz) -> SP_N first-order allpasses (a + z^-1) / (1 + a z^-1), whose group delay peaks at the
 * quarter rate's Nyquist, 5.5 kHz (SP_N (1 + a) / (1 - a) samples: the chirp) -> the loop's line (int32: a quiet
 * tail decays as a loud one does) -> back through a one-pole low-pass (DAMP) and the decay gain (SIZE). SIZE sets
 * the loop (40 .. 80 ms), its decay and the drip (the stages' coefficient: a longer spring disperses more, the
 * chirp reaching further down); DAMP the loop's low-pass; the loop's length wobbles slowly (the tail's pitch
 * drifts a little). Two pickups on the line, half and three eighths of the loop back, give the left and right.
 * Back to 44.1 kHz between samples. The allpasses' states in rev_ap's memory, the line in rev_comb's. */
#define SP_Q 4u                          /* the tank's rate: fs / SP_Q */
#define SP_NQ (BLOCK / SP_Q)             /* a block at that rate */
#define SP_LEN 2048u                     /* the loop's line (int32, 186 ms) */
#define SP_MASK (SP_LEN - 1u)
#ifndef SP_N
#define SP_N 48u                         /* allpass stages */
#endif
#define SP_A0 3523                       /* their coefficient, Q12: 0.86 at SIZE 0 .. (- SP_AS x (SIZE / 127)^2) */
#define SP_AS 900                        /* .. 0.64 at 127 (0.80 at 64): lower spreads the chirp further down */
#ifndef SP_DRIVE
#define SP_DRIVE (3 * 4096)              /* the dwell: the send into the soft clip, Q12 */
#endif
#ifndef SP_OUT
#define SP_OUT 4                         /* the pickups' gain, / 8 */
#endif
#ifndef SP_WOB                           /* (bobOS: the caller's, RATE) */
#define SP_WOB ((uint32_t)(0.35 * BLOCK / FS * 4294967296.0))   /* the wobble: ~0.35 Hz */
#define SP_DEP 192
#endif
_Static_assert(sizeof rev_cu.l / 4u >= SP_LEN && sizeof rev_u.sp / 4u >= SP_N + 1u && BLOCK % SP_Q == 0u,
               "SPRING in ROOM's buffers");
static struct {
    int32_t h1, h2, h3;                  /* the send's last three samples (the decimator) */
    int32_t lp, hp, he, size;            /* the loop's low-pass, low cut (and its step's remainder); its length (Q8,
                                          * glides) */
    int32_t m, s;                        /* the last mid and side out (quarter rate) */
    int32_t om, os;                      /* the output's low-pass (44.1 kHz: the images above 5.5 kHz down) */
    uint32_t ph;                         /* the wobble */
    int32_t a;                           /* the stages' coefficient (Q12, glides to SIZE's) */
    uint16_t w;                          /* the line's write index */
    int32_t x[SP_NQ];                    /* the block at the quarter rate */
} spr;
#define SP_AP(i, y) sh_tz(((i) - (y)) * ka, 12)    /* a stage's product (towards zero: no offset, no limit
                                                     * cycle in the loop) */
_Static_assert(SP_N % 4u == 0u && SP_Q == 4u, "SPRING: the stages 4 at a time, the output 4 samples a step");
ELX_INL int32_t tz15_64(int32_t a, int32_t b)  /* a b / 2^15 towards zero (64-bit product) */
{
    int64_t m = (int64_t)a * b;
    return (int32_t)((m + ((m >> 63) & 32767)) >> 15);
}

/* HALL (type 2): a smooth, dense, stereo reverb, in the shared buffers (its few states and one block of work in
 * the pool). ROOM's 4 combs each ring on their own (the metallic tone); here every echo goes round 8 lines that all
 * feed each other, and they run at half the rate (22.05 kHz: the same memory holds twice the time, so twice the
 * resonances, at half the work; the tail stops near 10 kHz, as a hall's air does). The send (every other sample of
 * it, low-passed 1 2 1; ROOM's level) -> a low cut (~110 Hz: no boom in a long tail) -> 2 allpass diffusers
 * (rev_ap: a drum's click smeared into a burst) -> into the 8 lines (pl_buf, mutually prime lengths, 21 .. 34 ms;
 * 1.4: each with a block's spare samples after its end, so the matrix writes a block straight in and only what
 * passed the end is copied to the start).
 * Lines 1, 2, 4, 7 are read through slow sines (+-HL_MOD samples, between samples; 0.37 or 0.74 Hz, each in its
 * own phase): the resonances drift instead of ringing. Lines 0, 3, 5, 6, read at their ends, go through a one-pole
 * low-pass (DAMP: the mixing takes every echo through them); every line through its gain (from its length: all
 * decay alike; RT60 below the damping 0.5 s at SIZE 0, 4 s at 90, 9 s at 127); then the 8 x 8 mixing: a conference
 * matrix (Paley, order 8: every line feeds the 7 others, +-1 each, none itself: no flutter at a line's own length),
 * with the send added. Stereo: left lines 0 3 4 -7, right 1 2 5 6; the return (mono) gets left + right, rev_side
 * left - right. Back to 44.1 kHz between samples. Rounding: a loud line's gain rounds to the nearest (the tail
 * decays as it should), a quiet one's towards zero (it ends in exact silence: no limit cycle), and the low-passes
 * keep their steps' remainders (no offset). */
#define HL_NL 8u                         /* lines */
#define HL_NAP 2u                        /* diffusers */
#define HL_NC (BLOCK / 2u)               /* a block at half the rate */
#define HL_MOD 8                         /* the taps' swing, samples (read 2 .. 18 samples short of the end) */
#define HL_LPM 0x69u                     /* the lines with a low-pass */
#define HL_KD(d) (32767 - (d) * 180)     /* its coefficient (Q15) for DAMP d: none at 0 .. ~1 kHz at 127 */
#define HL_LOUD 32                       /* a line this loud (two samples' sum) rounds its gain to the nearest */
#define HL_OUT 4                         /* the outputs' gain: the level of ROOM's tail */
static const uint16_t HL_LEN[HL_NL] ELX_HOT = {467, 509, 547, 593, 631, 673, 709, 743};   /* (+1 each: the mirror) */
static const uint16_t HL_AP[HL_NAP] ELX_HOT = {131, 307};
static const int16_t HL_APG[HL_NAP] ELX_HOT = {11469, 10240};               /* Q14: 0.7, 0.625 */
_Static_assert(467 + 509 + 547 + 593 + 631 + 673 + 709 + 743 + HL_NL * HL_NC <= sizeof pl_buf / 2u &&
               131 + 307 <= sizeof rev_u.ap / 2u, "HALL in PLATE's buffer and ROOM's allpasses");
_Static_assert(BLOCK % 2u == 0u && HL_NC + 2u * HL_MOD + 2u < 467u && HL_NC <= 131u, "HALL: one wrap a block at most");
static struct {                          /* HALL's state (in the pool) */
    uint16_t i[HL_NL], d[HL_NAP];        /* the lines' write indices, the diffusers' */
    int32_t lp[HL_NL], le[HL_NL];        /* the low-passes and their steps' remainders */
    int32_t x, m, s, hp, he;             /* the send's last sample, its low cut and that step's remainder; the
                                          * last mid and side out (half rate) */
    int16_t g[HL_NL], sz;                /* the lines' gains / sqrt(7) (Q14), for SIZE sz - 1 (0: none yet) */
    uint32_t ph;                         /* the taps' drift */
    uint8_t side;                        /* sd holds this block's stereo difference (HALL running) */
    int32_t sd[BLOCK];                   /* the block's left minus right */
    int32_t bx[HL_NC], l[HL_NC], r[HL_NC];   /* the block at half the rate: the diffused send, left, right */
    int16_t y[HL_NL][HL_NC];             /* the lines' ends */
} hl ELX_POOL;
#define rev_side (hl.sd)

/* SPRING (see above): a block (n = BLOCK), the mid added to out, the side into rev_side */
static __attribute__((noinline)) ELX_RAM void rev_spring(const int32_t *in_, int32_t *out, uint32_t n)
{
    uint32_t j, k, s = rv.size, w = spr.w, L, f, LA, LB;
    int32_t g = space_on ? 32112 : 19661 + (int32_t)s * 85;   /* the loop's gain: 0.6 .. 0.93 (SPACE: 0.98) */
    int32_t kl = 32767 - rv.damp * 124;                 /* its low-pass: none .. ~1.3 kHz */
    int32_t len = (int32_t)(441u + ((s * 441u) >> 7)) << 8, d;
    int32_t h1 = spr.h1, h2 = spr.h2, h3 = spr.h3, lp = spr.lp, hp = spr.hp, he = spr.he, mp = spr.m, sp = spr.s;
    int32_t om = spr.om, os = spr.os;
    int32_t *ln = rev_cu.l, *st = rev_u.sp, *x = spr.x, pin, ka = SP_A0 - (int32_t)(SP_AS * s * s / (127u * 127u));
    (void)n;
    if (!spr.size)
        spr.size = len, spr.a = ka;
    spr.a += clamp32(ka - spr.a, -4, 4);                /* (the drip glides: ~0.1% a block) */
    ka = spr.a;
    spr.size += clamp32(len - spr.size, -256, 256);     /* SIZE glides (a sample a block at most) */
    spr.ph += SP_WOB;
    d = spr.size + ((sine_at(spr.ph) * SP_DEP) >> 15);  /* the loop's length, +-0.75 samples of wobble (theirs), Q8 */
    L = (uint32_t)d >> 8;
    f = (uint32_t)d & 255u;
    LA = (uint32_t)spr.size >> 9;                        /* the pickups: half the loop back, three eighths */
    LB = (uint32_t)(spr.size * 3) >> 11;
    for (j = 0; j < SP_NQ; j++) {                       /* the send in, the loop's return added */
        const int32_t *v = in_ + SP_Q * j;
        int32_t y = (h1 + 2 * h2 + 3 * h3 + 4 * v[0] + 3 * v[1] + 2 * v[2] + v[3]) >> 4, r0, r1;
        h1 = v[1], h2 = v[2], h3 = v[3];
        y = softclip_in(clamp32(y, -65535, 65535), SP_DRIVE) >> 3;   /* the dwell (Q16 -> the tank's Q13) */
        r0 = ln[(w + j - L) & SP_MASK];
        r1 = ln[(w + j - L - 1u) & SP_MASK];
        lp += tz15_64(r0 + (int32_t)(((int64_t)(r1 - r0) * (int32_t)f) >> 8) - lp, kl);
        y += tz15_64(lp, g);                            /* (towards zero: a loop of floors holds an offset) */
        r0 = y - hp + he;                               /* the low cut, its step's remainder kept */
        he = r0 & 15;
        hp += r0 >> 4;
        x[j] = clamp32(y - hp, -131071, 131071);
    }
    pin = st[0];                                        /* the chain, 4 stages at a time over the block: stage k's */
    st[0] = x[SP_NQ - 1u];                              /* .. state its last output, pin its input's last */
    for (k = 1; k < SP_N; k += 4u) {
        int32_t y1 = st[k], y2 = st[k + 1u], y3 = st[k + 2u], y4 = st[k + 3u], p = pin, *q = x;
        const int32_t *e = x + SP_NQ;
        pin = y4;
        FM1_OPAQUE(q);
        do {                                            /* (a stage's input before: the last stage's output before) */
            int32_t i = *q, o;
            o = SP_AP(i, y1) + p, p = i;
            i = SP_AP(o, y2) + y1, y1 = o;
            o = SP_AP(i, y3) + y2, y2 = i;
            i = SP_AP(o, y4) + y3, y3 = o, y4 = i;
            *q++ = i;
        } while (q != e);
        st[k] = y1, st[k + 1u] = y2, st[k + 2u] = y3, st[k + 3u] = y4;
    }
    for (j = 0; j < SP_NQ; j++) {                       /* into the line; the pickups out, back to 44.1 kHz: */
        int32_t a, b, dm, ds, *o = out + SP_Q * j, *r = rev_side + SP_Q * j;   /* .. between samples, then a */
        ln[(w + j) & SP_MASK] = x[j];                   /* .. one-pole (~5 kHz: the images above 5.5 kHz down) */
        a = ln[(w + j - LA) & SP_MASK];
        b = ln[(w + j - LB) & SP_MASK];
        a = (a + b) * SP_OUT >> 3, b = a - ((b * SP_OUT) >> 2);   /* (the mid, the side) */
        dm = (a - mp) >> 2, ds = (b - sp) >> 2;         /* (the last step lands on it: no floor held) */
        mp += dm, sp += ds, om = sh_tz(om + mp, 1), os = sh_tz(os + sp, 1), o[0] += om, r[0] = os;
        mp += dm, sp += ds, om = sh_tz(om + mp, 1), os = sh_tz(os + sp, 1), o[1] += om, r[1] = os;
        mp += dm, sp += ds, om = sh_tz(om + mp, 1), os = sh_tz(os + sp, 1), o[2] += om, r[2] = os;
        mp = a, sp = b, om = sh_tz(om + mp, 1), os = sh_tz(os + sp, 1), o[3] += om, r[3] = os;
    }
    spr.w = (uint16_t)(w + SP_NQ);
    spr.h1 = h1, spr.h2 = h2, spr.h3 = h3, spr.lp = lp, spr.hp = hp, spr.he = he, spr.m = mp, spr.s = sp;
    spr.om = om, spr.os = os;
    hl.side = 1;
}

/* HALL's helpers. 2^-x, x Q16 (0 .. 16): Q15 (32768 at x = 0). 2^-x = 2^u / 2^(i + 1), u = 1 - frac(x); 2^u by a
 * cubic (1e-4) */
ELX_INL uint32_t exp2_neg(uint32_t x)
{
    uint32_t i = x >> 16, u = 32768u - ((x & 0xFFFFu) >> 1), p = 2579u;
    p = ((p * u) >> 15) + 7409u;
    p = ((p * u) >> 15) + 22780u;
    p = ((p * u) >> 15) + 32768u;
    return i < 15u ? p >> (i + 1u) : 0u;
}
/* the lines' gains for SIZE s: RT60 = 0.5 s * 2^(s / 30); a line of D samples (22.05 kHz) loses 60 dB in
 * RT60 * 22050 / D passes: g = 2^(-D * 3 log2(10) / (22050 * RT60)) = 2^(-D * 59.2 / 65536 * 2^(-s / 30)),
 * at most 0.99, over sqrt(7) (the matrix's rows have 7 entries of +-1: / sqrt(7) makes it orthogonal) */
static ELX_SMALL __attribute__((noinline)) ELX_RAM void hall_gains(int32_t s)
{
    uint32_t q = exp2_neg((uint32_t)s * 65536u / 30u), k, g;
    for (k = 0; k < HL_NL; k++) {
        g = exp2_neg((HL_LEN[k] * 59u * q) >> 15);
        hl.g[k] = (int16_t)(((g > 32440u ? 32440u : g) * 6193u) >> 15);
    }
    hl.sz = (int16_t)(s + 1);
}

/* an allpass diffuser over x[0 .. n) from q (its next samples, no wrap): its state rounded towards zero */
static inline ELX_RAM void hall_ap(int16_t *q, int32_t g, int32_t *x, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        int32_t y = q[i], v = x[i] + sh_tz(y * g, 14);
        q[i] = (int16_t)clamp32(v, -32768, 32767);
        x[i] = y - ((v * g + 8192) >> 14);
    }
}
/* a line's end over y[0 .. n) from b (no wrap; b[n] is still the line's: its mirror at the end): between b[i]
 * and b[i + 1], f / 256 of the way (rounded to the nearest), times its gain g (Q14). The gain's product: rounded
 * to the nearest while the line is loud (lo 0: the tail decays as it should), towards zero once it is quiet (lo 1:
 * the last steps of the tail, which then ends in exact silence) */
static inline ELX_RAM void hall_end(const int16_t *b, int32_t f, int16_t *y, uint32_t n, int32_t g, int lo)
{
    uint32_t i;
    if (lo)
        for (i = 0; i < n; i++)
            y[i] = (int16_t)sh_tz((b[i] + (((b[i + 1u] - b[i]) * f + 128) >> 8)) * g, 14);
    else
        for (i = 0; i < n; i++)
            y[i] = (int16_t)(((b[i] + (((b[i + 1u] - b[i]) * f + 128) >> 8)) * g + 8192) >> 14);
}
/* a line's end over y[0 .. n) from b (no wrap), through the low-pass (kd, Q15; the state *lp and its step's
 * remainder *le), times its gain g (rounded as hall_end's) */
static inline ELX_RAM void hall_end_lp(const int16_t *b, int16_t *y, uint32_t n, int32_t g, int lo, int32_t *lp, int32_t *le,
                               int32_t kd)
{
    uint32_t i;
    int32_t l = *lp, r = *le, e;
    if (lo)
        for (i = 0; i < n; i++) {
            e = (b[i] - l) * kd + r, r = e & 32767, l += e >> 15;
            y[i] = (int16_t)sh_tz(l * g, 14);
        }
    else
        for (i = 0; i < n; i++) {
            e = (b[i] - l) * kd + r, r = e & 32767, l += e >> 15;
            y[i] = (int16_t)((l * g + 8192) >> 14);
        }
    *lp = l;
    *le = r;
}
/* the block's HL_NC samples of a circular buffer of len from index d in at most two runs, no wrap inside them:
 * body with s (the run's start in the block) and k (its length); d moves on */
#define HL_RUNS(d, len, k, s, body)                                                         \
    for (s = 0; s < HL_NC; s += k) {                                                        \
        k = (len) - (d) < HL_NC - s ? (len) - (d) : HL_NC - s;                              \
        body;                                                                               \
        d = (d) + k >= (len) ? 0u : (d) + k;                                                \
    }

/* HALL (see above): a block of the send (n = BLOCK samples) -> the mid added to out, the side into rev_side. At
 * half the rate (HL_NC samples) in passes over the block, each with few states (every line is longer than a block:
 * what the lines give in this block was written before it) */
#define HL_LFO ((uint32_t)(0.37 * BLOCK / FS * 4294967296.0))   /* the drift: 0.37 Hz (even lines), 0.74 Hz (odd) */
static __attribute__((noinline)) ELX_RAM void rev_hall(const int32_t *in_, int32_t *out, uint32_t n)
{
    int16_t *b = pl_buf, *a = rev_ap, *o0, *o1, *o2, *o3, *o4, *o5, *o6, *o7;
    uint32_t i, k, s, m, d;
    int32_t kd = HL_KD(rv.damp);
    int32_t xp = hl.x, hp = hl.hp, he = hl.he, mp = hl.m, sp = hl.s;
    (void)n;
    if (hl.sz != (space_on ? 241 : rv.size + 1))     /* (SPACE: a tail of ~130 s, the lines at their 0.99) */
        hall_gains(space_on ? 240 : rv.size);
    for (i = 0; i < HL_NC; i++) {
        int32_t x = (xp + 2 * in_[2u * i] + in_[2u * i + 1u]) >> 2, v;   /* every other sample, 1 2 1 */
        xp = in_[2u * i + 1u];
        x = mulq15(clamp32(x, -262143, 262143), 2580);  /* (ROOM's level) */
        v = x - hp + he;                                /* the low cut, its step's remainder kept */
        he = v & 31;
        hp += v >> 5;
        hl.bx[i] = x - hp;
    }
    hl.x = xp, hl.hp = hp, hl.he = he;
    for (k = 0; k < HL_NAP; k++) {                      /* the diffusers */
        d = hl.d[k];
        HL_RUNS(d, HL_AP[k], m, s, hall_ap(a + d, HL_APG[k], hl.bx + s, m));
        hl.d[k] = (uint16_t)d;
        a += HL_AP[k];
    }
    hl.ph += HL_LFO;
    for (k = 0; k < HL_NL; k++) {                       /* the lines' ends */
        int32_t g = hl.g[k], f = 0, lo;
        if ((HL_LPM >> k) & 1u)
            d = hl.i[k];                                /* (low-passed: the line's end) */
        else {                                          /* (drifting: HL_MOD + 2 +- HL_MOD samples short of it) */
            uint32_t r = (uint32_t)(((HL_MOD + 2) << 8) +
                                    ((sine_at(hl.ph * (1u + (k & 1u)) + k * 0x2C000000u) * HL_MOD) >> 7));
            f = (int32_t)(r & 255u);
            d = hl.i[k] + (r >> 8);
            d = d >= HL_LEN[k] ? d - HL_LEN[k] : d;
        }
        s = d + HL_LEN[k] / 2u;                         /* quiet? (two samples half a line apart) */
        s = s >= HL_LEN[k] ? s - HL_LEN[k] : s;
        lo = (b[d] < 0 ? -b[d] : b[d]) + (b[s] < 0 ? -b[s] : b[s]) < HL_LOUD;
        if ((HL_LPM >> k) & 1u) {
            HL_RUNS(d, HL_LEN[k], m, s, hall_end_lp(b + d, hl.y[k] + s, m, g, lo, &hl.lp[k], &hl.le[k], kd));
        } else {
            HL_RUNS(d, HL_LEN[k], m, s, hall_end(b + d, f, hl.y[k] + s, m, g, lo));
        }
        b += HL_LEN[k] + HL_NC;
    }
    b = pl_buf;                                         /* (each line's block written from its index on: past its */
    o0 = b + hl.i[0], b += HL_LEN[0] + HL_NC;           /* .. end into its spare samples, copied below) */
    o1 = b + hl.i[1], b += HL_LEN[1] + HL_NC;
    o2 = b + hl.i[2], b += HL_LEN[2] + HL_NC;
    o3 = b + hl.i[3], b += HL_LEN[3] + HL_NC;
    o4 = b + hl.i[4], b += HL_LEN[4] + HL_NC;
    o5 = b + hl.i[5], b += HL_LEN[5] + HL_NC;
    o6 = b + hl.i[6], b += HL_LEN[6] + HL_NC;
    o7 = b + hl.i[7];
    for (i = 0; i < HL_NC; i++) {
        int32_t y0 = hl.y[0][i], y1 = hl.y[1][i], y2 = hl.y[2][i], y3 = hl.y[3][i];
        int32_t y4 = hl.y[4][i], y5 = hl.y[5][i], y6 = hl.y[6][i], y7 = hl.y[7][i], x = hl.bx[i];
        int32_t t, p0, p1, p2, p3, p4, p5, p6;
        hl.l[i] = y0 + y3 + y4 - y7;                    /* the outputs */
        hl.r[i] = y1 + y2 + y5 + y6;
        /* the matrix: C = [0 1; -1 Q], Q (7 x 7) = chi(j - i), the quadratic character mod 7 (+1 at distances
         * 1 2 4, -1 at 3 5 6): row 1 + i of Q y = 2 (the three at +1) - (the sum of the 7) + y_1+i */
        t = y1 + y2 + y3 + y4 + y5 + y6 + y7;
        p0 = y2 + y3 + y5, p1 = y3 + y4 + y6, p2 = y4 + y5 + y7, p3 = y5 + y6 + y1;
        p4 = y6 + y7 + y2, p5 = y7 + y1 + y3, p6 = y1 + y2 + y4;
        y0 = x - (y0 + t);                              /* (rows 1 .. 6: + the send - y0 - t, row 7: - the send) */
        o0[i] = (int16_t)clamp32(t + x, -32768, 32767);   /* (+ the send: signs spread over the rows) */
        o1[i] = (int16_t)clamp32(2 * p0 + y1 + y0, -32768, 32767);
        o2[i] = (int16_t)clamp32(2 * p1 + y2 + y0, -32768, 32767);
        o3[i] = (int16_t)clamp32(2 * p2 + y3 + y0, -32768, 32767);
        o4[i] = (int16_t)clamp32(2 * p3 + y4 + y0, -32768, 32767);
        o5[i] = (int16_t)clamp32(2 * p4 + y5 + y0, -32768, 32767);
        o6[i] = (int16_t)clamp32(2 * p5 + y6 + y0, -32768, 32767);
        o7[i] = (int16_t)clamp32(2 * p6 + y7 + y0 - 2 * x, -32768, 32767);
    }
    b = pl_buf;
    for (k = 0; k < HL_NL; k++) {                       /* past the end: to the start; the mirror (b[len] = b[0]) */
        d = hl.i[k] + HL_NC;
        if (d > HL_LEN[k]) {                            /* (b[len] written above: position 0's) */
            d -= HL_LEN[k];
            for (i = 0; i < d; i++)
                b[i] = b[HL_LEN[k] + i];
        } else {
            if (!hl.i[k])                               /* (b[0] written above) */
                b[HL_LEN[k]] = b[0];
            d = d == HL_LEN[k] ? 0u : d;
        }
        hl.i[k] = (uint16_t)d;
        b += HL_LEN[k] + HL_NC;
    }
    for (i = 0; i < HL_NC; i++) {                       /* back to 44.1 kHz, between samples */
        int32_t mm = (hl.l[i] + hl.r[i]) * HL_OUT, ss = (hl.l[i] - hl.r[i]) * HL_OUT;
        out[2u * i] += (mp + mm) >> 1;
        out[2u * i + 1u] += mm;
        rev_side[2u * i] = (sp + ss) >> 1;
        rev_side[2u * i + 1u] = ss;
        mp = mm;
        sp = ss;
    }
    hl.m = mp, hl.s = sp;
    hl.side = 1;
}

/* PLATE (type 3, 22): Clouds' reverb (Mutable Instruments Clouds, clouds/dsp/fx/reverb.h, Emilie Gillet, MIT;
 * Rings and Elements use the same): Jon Dattorro's plate, the Griesinger topology. The send -> 4 allpass diffusers
 * (the first smeared by a slow LFO inside its own loop) -> a figure eight of two branches, each a delay (the other
 * branch's, read with a krt gain; the first through a slow LFO, a chorus on the tail), a one-pole low-pass, 2
 * allpasses, then its delay: the left out of the first branch, the right of the second. Clouds runs at 32 kHz; here
 * at half rate (22.05 kHz, as HALL) with its lengths scaled to it (x 0.689: the same plate, 11,283 samples), in
 * fixed point, finer than Clouds' 12-bit format (a line's int16 holds 16384 to the unit: 2x headroom, the send in at
 * 0.2). The lines: the 4 diffusers in ROOM's allpass buffer, two in its combs, four in pl_buf (the pool). SIZE:
 * the decay (Clouds' reverb time, 0.35 .. 0.98; SPACE 0.995), DAMP: the low-pass (none .. ~900 Hz), Clouds'
 * diffusion (0.625) as it is. Elixir: the loops' products round to the nearest (towards zero, the tail died far
 * sooner than Clouds' float), towards zero once the return is quiet (it ends in silence: no limit cycle) */
#define PL_N 10u
enum { PL_AP1, PL_AP2, PL_AP3, PL_AP4, PL_D1A, PL_D1B, PL_DEL1, PL_D2A, PL_D2B, PL_DEL2 };
static const uint16_t PL_LEN[PL_N] ELX_HOT = {78, 112, 166, 275, 1139, 1404, 2350, 1318, 1146, 3295};   /* (Clouds' x 0.689) */
_Static_assert(78 + 112 + 166 + 275 <= sizeof rev_u.ap / 2u && 1404 + 3295 <= sizeof rev_comb / 2u,
               "PLATE: the diffusers in ROOM's allpasses, D1B and DEL2 in its combs");
#define PL_KAP 20480                     /* Clouds' diffusion, 0.625 (Q15) */
#define PL_GAIN 6554                     /* the send in (Clouds' input gain 0.2; Q15) */
#define PL_QUIET 24u                     /* the outputs below it (Q14 x 2, ~-60 dB): the products towards zero */
#define PL_OUT 6                         /* the outputs' gain: about HALL's level (a kick's tail, a snare's) */
#ifndef PL_SW1                           /* the LFOs' swings, samples (Clouds' 60 and 100, scaled; the host's compare
                                          * sets them to 0) */
#define PL_SW1 41u
#define PL_SW2 69u
#endif
#define PL_LFO1 ((uint32_t)(0.5 * BLOCK / FS * 4294967296.0))   /* Clouds' LFOs: 0.5 Hz (the diffuser), 0.3 Hz */
#define PL_LFO2 ((uint32_t)(0.3 * BLOCK / FS * 4294967296.0))
/* The lines (1.4: Clouds' own way, one write pointer a buffer, each line at a fixed offset from it): the lines
 * in one buffer share its pointer, which moves back a sample at a time and wraps at the buffer's lines' total (3
 * pointers, not a head a line); line k's sample d back is the buffer's (w + PL_OFF[k] + d) mod PL_T. The same values
 * as a buffer a line (each starts from zeros) */
#define PL_T0 (78u + 112u + 166u + 275u)        /* rev_u.ap: AP1 .. AP4 */
#define PL_T1 (1404u + 3295u)                   /* rev_comb: D1B, DEL2 */
#define PL_T2 (1139u + 2350u + 1318u + 1146u)   /* pl_buf: D1A, DEL1, D2A, D2B */
static const uint8_t PL_GRP[PL_N] ELX_HOT = {0, 0, 0, 0, 2, 1, 2, 2, 2, 1};
static const uint16_t PL_OFF[PL_N] ELX_HOT = {0, 78, 78 + 112, 78 + 112 + 166, 0, 0, 1139, 1139 + 2350, 1139 + 2350 + 1318,
                                      1404};
static struct {
    uint16_t w[3];                       /* the buffers' write pointers */
    int32_t lp1, lp2, x, m, s;           /* the branches' low-passes; the send's last sample; the last mid, side */
    uint32_t ph1, ph2;
    uint8_t lo;                          /* the last block was quiet: towards zero (as HALL's lo) */
} plt;
#define PL_AI __attribute__((always_inline)) static inline
PL_AI int16_t *pl_at(const uint32_t *w, uint32_t k, uint32_t d)   /* line k, d samples back (d < its length) */
{
    uint32_t g = PL_GRP[k], t = g == 0u ? PL_T0 : g == 1u ? PL_T1 : PL_T2, i = w[g] + PL_OFF[k] + d;
    return (g == 0u ? rev_u.ap : g == 1u ? rev_comb : pl_buf) + (i >= t ? i - t : i);
}
PL_AI int32_t pl_rd(const uint32_t *w, uint32_t k, uint32_t d) { return *pl_at(w, k, d); }
PL_AI void pl_wr(const uint32_t *w, uint32_t k, uint32_t d, int32_t v) { *pl_at(w, k, d) = (int16_t)clamp32(v, -32768, 32767); }
PL_AI int32_t pl_sh(int32_t m, uint32_t sh, int lo)   /* the loops' products: to the nearest, or towards zero */
{
    return lo ? sh_tz(m, sh) : sh_rn(m, sh);
}
PL_AI int32_t pl_interp(const uint32_t *w, uint32_t k, uint32_t d8, int lo)   /* .. d8 / 256 back, between samples */
{
    int32_t a = pl_rd(w, k, d8 >> 8), b = pl_rd(w, k, (d8 >> 8) + 1u);
    return a + pl_sh((b - a) * (int32_t)(d8 & 255u), 8, lo);
}
PL_AI int32_t pl_ap(const uint32_t *w, uint32_t k, int32_t acc, int32_t g, int lo)   /* an allpass: Read TAIL x g,
                                                                                   * WriteAllPass x -g */
{
    int32_t r = pl_rd(w, k, PL_LEN[k] - 1u);
    acc += pl_sh(r * g, 15, lo);
    pl_wr(w, k, 0, acc);
    return pl_sh(clamp32(acc, -32768, 32767) * -g, 15, lo) + r;
}
/* a block (lo: the rounding, a constant: a function each, no test a product) */
PL_AI uint32_t plate_run(const int32_t *in_, int32_t *out, int lo)
{
    int32_t krt = space_on ? 32604 : 11469 + (int32_t)rv.size * 162;   /* 0.35 .. 0.98 (Q15) */
    int32_t klp = 32767 - (int32_t)rv.damp * 193, xp = plt.x, mp = plt.m, sp = plt.s, lp1 = plt.lp1, lp2 = plt.lp2;
    uint32_t i, l1, l2, pk = 0, w[3] = {plt.w[0], plt.w[1], plt.w[2]};
    plt.ph1 += PL_LFO1;
    plt.ph2 += PL_LFO2;
    l1 = (uint32_t)(sine_at(plt.ph1) + 32768) >> 1;   /* (0 .. 32767: Clouds' cosines, 0 .. 1) */
    l2 = (uint32_t)(sine_at(plt.ph2) + 32768) >> 1;
    l1 = (7u << 8) + ((PL_SW1 * l1) >> 7);              /* (the taps, d8) */
    l2 = (3225u << 8) + ((PL_SW2 * l2) >> 7);
    for (i = 0; i < HL_NC; i++) {
        int32_t x = (xp + 2 * in_[2u * i] + in_[2u * i + 1u]) >> 2, acc, ap, wl, wr, mm, ss;   /* (1 2 1) */
        xp = in_[2u * i + 1u];
        w[0] = w[0] ? w[0] - 1u : PL_T0 - 1u;
        w[1] = w[1] ? w[1] - 1u : PL_T1 - 1u;
        w[2] = w[2] ? w[2] - 1u : PL_T2 - 1u;
        acc = pl_interp(w, PL_AP1, l1, lo);             /* the smear: AP1 into itself, 69 back */
        pl_wr(w, PL_AP1, 69, acc);
        acc = mulq15(clamp32(x, -262143, 262143), PL_GAIN) >> 1;   /* (Q15 audio -> the lines' Q14) */
        acc = pl_ap(w, PL_AP1, acc, PL_KAP, lo);
        acc = pl_ap(w, PL_AP2, acc, PL_KAP, lo);
        acc = pl_ap(w, PL_AP3, acc, PL_KAP, lo);
        ap = pl_ap(w, PL_AP4, acc, PL_KAP, lo);
        acc = clamp32(ap + pl_sh(pl_interp(w, PL_DEL2, l2, lo) * krt, 15, lo), -32768, 32767);
        lp1 = acc + pl_sh((lp1 - acc) * (32767 - klp), 15, lo);   /* (towards the input: no stuck DC) */
        acc = pl_ap(w, PL_D1A, lp1, -PL_KAP, lo);
        acc = pl_ap(w, PL_D1B, acc, PL_KAP, lo);
        pl_wr(w, PL_DEL1, 0, acc);
        wl = 2 * clamp32(acc, -32768, 32767);
        acc = clamp32(ap + pl_sh(pl_rd(w, PL_DEL1, PL_LEN[PL_DEL1] - 1u) * krt, 15, lo), -32768, 32767);
        lp2 = acc + pl_sh((lp2 - acc) * (32767 - klp), 15, lo);
        acc = pl_ap(w, PL_D2A, lp2, PL_KAP, lo);
        acc = pl_ap(w, PL_D2B, acc, -PL_KAP, lo);
        pl_wr(w, PL_DEL2, 0, acc);
        wr = 2 * clamp32(acc, -32768, 32767);
        mm = ((wl + wr) * PL_OUT) >> 2;              /* (Q14 x 2: back to the others' level) */
        ss = ((wl - wr) * PL_OUT) >> 2;
        out[2u * i] += (mp + mm) >> 1;               /* back to 44.1 kHz, between samples */
        out[2u * i + 1u] += mm;
        rev_side[2u * i] = (sp + ss) >> 1;
        rev_side[2u * i + 1u] = ss;
        mp = mm;
        sp = ss;
        pk |= (uint32_t)elx_iabs(wl) | (uint32_t)elx_iabs(wr);
    }
    plt.x = xp, plt.m = mp, plt.s = sp, plt.lp1 = lp1, plt.lp2 = lp2;
    plt.w[0] = (uint16_t)w[0], plt.w[1] = (uint16_t)w[1], plt.w[2] = (uint16_t)w[2];
    return pk;
}
static __attribute__((noinline)) ELX_RAM uint32_t plate_rn(const int32_t *in_, int32_t *out) { return plate_run(in_, out, 0); }
static __attribute__((noinline)) ELX_RAM uint32_t plate_tz(const int32_t *in_, int32_t *out) { return plate_run(in_, out, 1); }
static ELX_RAM void rev_plate(const int32_t *in_, int32_t *out, uint32_t n)
{
    (void)n;
    plt.lo = (plt.lo ? plate_tz(in_, out) : plate_rn(in_, out)) < PL_QUIET;
    hl.side = 1;
}

/* the reverb's buffers and states to silence (the model changed). The lines are the caller's to clear */
static ELX_RAM void rev_clear(void)
{
    uint32_t i;
    for (i = 0; i < HL_NL; i++)
        hl.lp[i] = hl.le[i] = 0;
    spr.h1 = spr.h2 = spr.h3 = spr.lp = spr.hp = spr.he = spr.m = spr.s = spr.om = spr.os = 0;
    hl.x = hl.m = hl.s = hl.hp = hl.he = 0;
    plt.lp1 = plt.lp2 = plt.x = plt.m = plt.s = 0;
}
