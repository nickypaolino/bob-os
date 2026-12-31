/* SPDX-License-Identifier: GPL-3.0-only
 * FMini-1's voice (github.com/ruppert/fmini-1 193f47f, firmware/src/eng_fmini.c and eng_fmini_filter.h, GPL-3.0-only): three
 * oscillators, the mixer and the Minimoog ladder with its contour, word for word, and what it calls from Felucca-Engines
 * (github.com/hugelton/Felucca-Engines, dsp.c, MIT, LICENSE-felucca-engines-MIT). Cut out with bobOS's tools, not edited, but for
 * the waves its basses do not use (FMINI_ALL_WAVES) and one line, marked bobOS: where the voice's sound leaves it (FMINI_OUT). core/bass_mini.c includes it and gives it one track. */

/* ---- Felucca-Engines, dsp.c ---- */
static inline int32_t mulq15(int32_t a, int32_t b) { return (a * b) >> 15; }
static inline int32_t mulq16(int32_t a, uint32_t k)
{
    return (int32_t)(((a >> 16) * (int32_t)k) + (int32_t)(((uint32_t)(a & 0xFFFF) * k) >> 16));
}
static inline int32_t clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline uint32_t noise32(int32_t *st)
{
    uint32_t s = (uint32_t)*st;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    *st = (int32_t)s;
    return s;
}
static inline int32_t softclip(int32_t x)
{
    int32_t a = x < 0 ? -x : x, i = a >> 8, y;
    if (i >= 256)
        y = TANH_Q15[256];                           /* continuous with the table */
    else
        y = TANH_Q15[i] + (((TANH_Q15[i + 1] - TANH_Q15[i]) * (a & 255)) >> 8);
    return x < 0 ? -y : y;
}
static inline int32_t osc_tri(uint32_t ph)
{
    int32_t s = (int32_t)(ph >> 15);                 /* 0..131071 */
    return s < 65536 ? s - 32768 : 98303 - s;
}
static inline uint32_t pitch_inc(uint32_t p)
{
    uint32_t i = p + 64u, o = (i * 21846u) >> 22;     /* i / 192: the octave above PITCH_OCT's - 10 */
    return PITCH_OCT[i - o * 192u] >> (10u - o);
}
static inline uint32_t cents_inc(int32_t pitch16, int32_t ct, int32_t fine)
{
    int32_t d16 = ct * 16 / 100, rem = ct * 16 - d16 * 100;          /* rem: 1/1600 semitone */
    uint32_t inc = pitch_inc(clamp(pitch16 + d16, 0, 2047));
    return inc + (uint32_t)((int32_t)(inc >> 12) * (rem * 2367 / 16000 + fine));
}

/* ---- FMini-1, eng_fmini_filter.h ---- */
#define FMINI_KC_Q12 11955          /* the loop gain at which the ladder sings, Q12 */
#define FMINI_GM0 16             /* the first MIDI note of FMINI_G / FMINI_GX */
#define FMINI_GN 122              /* their length */
#define FMINI_NOTE0 41           /* the keyboard's 0 V: the lowest key, F */
#define FMINI_FOSC_MAX16 2154      /* the singing pitch's ceiling, MIDI x 16 */
#define FMINI_CNTR_FULL16 1210     /* the contour's full swing, MIDI x 16 (6.3 octaves) */
#ifndef FMINI_RO_HOT
#define FMINI_RO_HOT
#endif
static const int16_t FMINI_CUT[128] FMINI_RO_HOT = {   /* CUTOFF 0..127 -> the singing pitch, MIDI x 16 (the dial's -5 .. +5) */
    453, 461, 468, 476, 483, 491, 498, 506,
    514, 521, 529, 536, 544, 553, 567, 581,
    594, 608, 621, 635, 649, 662, 676, 689,
    703, 716, 730, 744, 757, 771, 784, 798,
    812, 825, 839, 852, 866, 880, 893, 911,
    929, 947, 965, 983, 1001, 1019, 1037, 1055,
    1073, 1091, 1109, 1127, 1145, 1163, 1181, 1199,
    1217, 1235, 1253, 1270, 1288, 1306, 1324, 1342,
    1360, 1377, 1394, 1411, 1428, 1445, 1462, 1479,
    1496, 1513, 1530, 1547, 1564, 1581, 1599, 1616,
    1633, 1651, 1668, 1685, 1703, 1720, 1737, 1755,
    1772, 1789, 1803, 1818, 1832, 1847, 1861, 1876,
    1890, 1905, 1919, 1934, 1948, 1963, 1977, 1992,
    2006, 2021, 2035, 2050, 2064, 2079, 2093, 2108,
    2122, 2137, 2151, 2154, 2154, 2154, 2154, 2154,
    2154, 2154, 2154, 2154, 2154, 2154, 2154, 2154,
};
static const uint16_t FMINI_K[128] FMINI_RO_HOT = {   /* EMPHASIS 0..127 -> the feedback gain, Q12 */
    0, 7, 13, 20, 26, 33, 40, 46,
    53, 59, 66, 72, 79, 91, 115, 140,
    164, 189, 213, 238, 262, 287, 311, 336,
    360, 385, 470, 596, 722, 849, 975, 1101,
    1243, 1431, 1619, 1807, 1996, 2184, 2372, 2628,
    2892, 3155, 3419, 3682, 3946, 4210, 4473, 4737,
    5000, 5264, 5527, 5757, 5851, 5945, 6039, 6134,
    6228, 6322, 6416, 6510, 6604, 6698, 6792, 6887,
    6981, 7075, 7169, 7263, 7357, 7451, 7546, 7640,
    7734, 7828, 7922, 8016, 8110, 8220, 8332, 8445,
    8558, 8671, 8784, 8897, 9010, 9123, 9236, 9349,
    9462, 9579, 9729, 9880, 10031, 10181, 10332, 10482,
    10690, 10915, 11141, 11367, 11593, 11819, 12000, 12113,
    12226, 12339, 12452, 12565, 12678, 12791, 12903, 13016,
    13129, 13242, 13355, 13475, 13597, 13720, 13842, 13964,
    14087, 14209, 14331, 14454, 14576, 14699, 14821, 14943,
};
static const uint16_t FMINI_TRIM[128] FMINI_RO_HOT = {   /* EMPHASIS 0..127 -> the passband's extra loss, Q12 */
    4096, 4088, 4079, 4071, 4063, 4055, 4047, 4038,
    4030, 4022, 4014, 4005, 3997, 3994, 4003, 4012,
    4020, 4029, 4037, 4045, 4053, 4061, 4069, 4077,
    4085, 4092, 4096, 4096, 4096, 4096, 4096, 4091,
    4088, 4096, 4096, 4096, 4096, 4096, 4094, 4096,
    4096, 4096, 4096, 4096, 4096, 4080, 4060, 4036,
    4008, 3978, 3944, 3912, 3896, 3880, 3863, 3846,
    3829, 3812, 3795, 3777, 3759, 3741, 3722, 3704,
    3695, 3695, 3695, 3694, 3694, 3693, 3692, 3690,
    3689, 3687, 3685, 3682, 3680, 3667, 3651, 3634,
    3618, 3601, 3584, 3567, 3550, 3533, 3515, 3497,
    3479, 3463, 3465, 3466, 3466, 3467, 3467, 3466,
    3455, 3446, 3446, 3446, 3446, 3446, 3446, 3446,
    3446, 3446, 3446, 3446, 3446, 3446, 3446, 3446,
    3446, 3446, 3446, 3446, 3446, 3446, 3446, 3446,
    3446, 3446, 3446, 3446, 3446, 3446, 3446, 3446,
};
static const uint16_t FMINI_CNTR[128] FMINI_RO_HOT = {   /* AMOUNT OF CONTOUR 0..127 -> the contour's share, Q15 (the CA-72's taper) */
    0, 215, 429, 644, 859, 1073, 1288, 1503,
    1717, 1932, 2147, 2361, 2576, 2791, 3005, 3220,
    3435, 3649, 3864, 4079, 4293, 4508, 4723, 4937,
    5152, 5367, 5581, 5796, 6011, 6225, 6440, 6655,
    6889, 7184, 7480, 7775, 8070, 8365, 8660, 8955,
    9251, 9546, 9841, 10136, 10431, 10726, 11022, 11317,
    11612, 11907, 12202, 12506, 12845, 13185, 13524, 13863,
    14203, 14542, 14881, 15220, 15560, 15899, 16238, 16578,
    16894, 17187, 17480, 17773, 18066, 18359, 18652, 18945,
    19238, 19531, 19824, 20117, 20410, 20703, 20996, 21289,
    21582, 21875, 22168, 22461, 22754, 23047, 23340, 23633,
    23926, 24219, 24512, 24805, 25098, 25391, 25684, 25977,
    26208, 26420, 26632, 26843, 27055, 27266, 27478, 27689,
    27901, 28113, 28324, 28536, 28747, 28959, 29170, 29382,
    29594, 29805, 30017, 30228, 30440, 30651, 30863, 31074,
    31286, 31498, 31709, 31921, 32132, 32344, 32555, 32767,
};
static const uint32_t FMINI_G[122] FMINI_RO_HOT = {   /* stage pole G = g/(1+g), Q24, per semitone of the singing pitch */
    35796, 37919, 40169, 42551, 45075, 47748,
    50578, 53576, 56751, 60114, 63675, 67446,
    71439, 75668, 80146, 84888, 89908, 95224,
    100853, 106812, 113120, 119799, 126869, 134352,
    142274, 150658, 159532, 168923, 178861, 189377,
    200504, 212276, 224730, 237905, 251840, 266578,
    282165, 298646, 316072, 334494, 353967, 374549,
    396298, 419279, 443557, 469201, 496284, 524880,
    555069, 586934, 620559, 656034, 693453, 732911,
    774510, 818354, 864550, 913209, 964448, 1018385,
    1075141, 1134844, 1197621, 1263605, 1332930, 1405735,
    1482158, 1562341, 1646428, 1734564, 1826894, 1923563,
    2024718, 2130502, 2241061, 2356535, 2477063, 2602783,
    2733826, 2870322, 3012392, 3160156, 3313726, 3473208,
    3638702, 3810302, 3988096, 4172164, 4362582, 4559421,
    4762749, 4972630, 5189130, 5412316, 5642259, 5879039,
    6122751, 6373505, 6631435, 6896708, 7169527, 7450148,
    7738886, 8036132, 8342372, 8658203, 8984366, 9321773,
    9671552, 10035098, 10414139, 10810831, 11227874, 11668678,
    12137589, 12640214, 13183892, 13778388, 14436978, 15132131,
    15132131, 15132131,
};
static const uint32_t FMINI_GX[122] FMINI_RO_HOT = {   /* the feedback lag pole's G, Q24 */
    27170, 28783, 30492, 32301, 34218, 36249,
    38399, 40677, 43090, 45645, 48351, 51217,
    54253, 57468, 60873, 64479, 68297, 72341,
    76623, 81157, 85959, 91042, 96425, 102124,
    108158, 114545, 121307, 128466, 136043, 144063,
    152552, 161537, 171045, 181106, 191753, 203018,
    214937, 227546, 240883, 254991, 269912, 285691,
    302376, 320017, 338666, 358379, 379213, 401230,
    424493, 449069, 475028, 502442, 531389, 561948,
    594203, 628241, 664151, 702029, 741973, 784085,
    828470, 875239, 924504, 976383, 1030998, 1088473,
    1148937, 1212523, 1279366, 1349605, 1423382, 1500843,
    1582136, 1667411, 1756820, 1850519, 1948664, 2051413,
    2158925, 2271358, 2388875, 2511635, 2639799, 2773528,
    2912983, 3058326, 3209716, 3367318, 3531293, 3701809,
    3879034, 4063142, 4254315, 4452744, 4658630, 4872194,
    5093676, 5323341, 5561491, 5808467, 6064661, 6330531,
    6606613, 6893539, 7192062, 7503083, 7827684, 8167178,
    8523162, 8897593, 9292890, 9712061, 10158889, 10638178,
    11156112, 11720769, 12342889, 13037051, 13823549, 14674377,
    14674377, 14674377,
};

/* ---- FMini-1, eng_fmini.c ---- */
enum {                           /* the patch's bytes */
    FG_R1, FG_R2, FG_R3,         /* range: 0 LO, 1 32', 2 16', 3 8', 4 4', 5 2' */
    FG_W1, FG_W2, FG_W3,         /* wave: 0 TRI, 1 SHARK, 2 SAW, 3 SQR, 4 PLS W, 5 PLS N, 6 SIN */
    FG_F2, FG_F3,                /* OSC 2 / 3 frequency, 64 = 0, +-7 semitones */
    FG_L1, FG_L2, FG_L3, FG_LN,  /* mixer levels 0..127 (a squared curve) */
    FG_SW1,                      /* FS_ bits */
    FG_SW2,                      /* FT_ bits */
    FG_TUNE,                     /* 64 = A 440, +-100 cents */
    FG_MMIX,                     /* modulation source: 0 LFO .. 127 noise */
    FG_KBD,                      /* keyboard tracking of the cutoff, 0..127 = 0..1 */
    FG_GLID,                     /* glide time kept while the GLIDE switch is off (P_GLIDE holds it while on) */
    FG_DC2L, FG_DC2H,            /* DET 2 in cents: a signed 16-bit (low, high byte), -700 .. +700 (1.14.12) */
    FG_DC3L, FG_DC3H,            /* DET 3 in cents, the same */
    FG_BPML, FG_BPMH,            /* TEMPO in BPM, 7 bits each (lo, hi): 40 .. 240; 0 = none (the song's tempo stays) (1.14.25) */
    FG_NUM
};
enum { FS_O1 = 1, FS_O2 = 2, FS_O3 = 4, FS_NZ = 8, FS_PINK = 16, FS_MOSC = 32, FS_MFLT = 64 };   /* FG_SW1 */
enum { FT_GLIDE = 1, FT_SQR = 2, FT_HP = 4 };                                                      /* FG_SW2 (FT_HP: the high-pass output, 1.x) */

FMINI_HOT static int32_t fmini_det(const uint8_t *g, uint32_t lo)
{
    int32_t m = g[lo] | (int32_t)(g[lo + 1] & 7) << 7;
    return g[lo + 1] & 8 ? -m : m;
}
static inline int32_t fmini_shark(uint32_t ph)            /* a triangle that rises for 3/4 of the cycle */
{
    uint32_t x = ph >> 16;
    return x < 49152u ? (int32_t)((x * 43691u) >> 15) - 32768 : 32767 - (int32_t)((x - 49152u) * 4u);
}

/* the ladder's input is the mixer's sum halved (6 dB below full scale) and its output raised by the same: the
 * CA-72's ladder runs well under its pairs' knee, so a sawtooth or triangle comes out as drawn (its 3rd harmonic
 * at -20 dB in the triangle, measured on the CA-72 oscillator through the open ladder), while the singing sits at
 * the CA-72's level against the waveform. Harmonics relative to the fundamental; a shift, not a gain change. */
#define FMINI_LADDER_IN 2         /* 12 dB below full scale: the ladder stays under its knee at every oscillator level */
/* the differential pair: tanh with its bias, the bias's own offset taken away (the CA-72's pairs sit on a bias; its 2nd
 * harmonic at full level is -37 dB, the triangle's odd harmonics unchanged). pair_off = softclip(FMINI_PAIR_BIAS), once a block */
#define FMINI_PAIR_BIAS 1500
static inline int32_t pairb(int32_t x, int32_t pair_off)
{
    return softclip(x + FMINI_PAIR_BIAS) - pair_off;
}

/* one oscillator of the mix: mix[i] += its sample at level g (Q15); a loop per wave. keep = -1 adds to what the mix
 * holds; keep = 0 writes it (the first oscillator: no zeroing pass, 0 + x = x exactly).
 * The polyBLEP residual is zero except within one step of a wrap: its bounds (lo, hi) and the step d are
 * worked out once per call, so each sample tests two constants (the same branches as dsp.c's blep, same bits). */
static inline int32_t fm_blep(uint32_t ph, uint32_t d, uint32_t lo, uint32_t hi)
{
    int32_t x;
    if (ph < lo) {
        x = (int32_t)(ph / d);
        return x + x - ((x * x) >> 15) - 32768;
    }
    if (ph > hi) {
        x = -(int32_t)((0xFFFFFFFFu - ph) / d);
        return ((x * x) >> 15) + x + x + 32768;
    }
    return 0;
}

FMINI_HOT static void fmini_wave(uint32_t w, uint32_t *php, uint32_t inc, int32_t g, int32_t *mix, uint32_t n, int32_t keep)
{
    uint32_t ph = *php, i, d = inc >> 15;
    uint32_t lo = d ? inc : 0u, hi = d ? 0xFFFFFFFFu - inc : 0xFFFFFFFFu;   /* d == 0: no residual at all (dsp.c blep) */
    switch (w) {
    case 0:
        for (i = 0; i < n; i++) {
            mix[i] = (mix[i] & keep) + mulq15(osc_tri(ph), g);
            ph += inc;
        }
        break;
#if FMINI_ALL_WAVES
    case 1:
        for (i = 0; i < n; i++) {
            mix[i] = (mix[i] & keep) + mulq15(fmini_shark(ph), g);
            ph += inc;
        }
        break;
#endif
    case 2:
        for (i = 0; i < n; i++) {
            mix[i] = (mix[i] & keep) + mulq15(((int32_t)(ph >> 16) - 32768) - fm_blep(ph, d, lo, hi), g);
            ph += inc;
        }
        break;
    case 3:                                             /* PULSE 50 %: the saw minus the saw half a turn on */
        for (i = 0; i < n; i++) {
            uint32_t q = ph + 0x80000000u;
            mix[i] = (mix[i] & keep) + mulq15((((int32_t)(ph >> 16) - 32768) - fm_blep(ph, d, lo, hi)
                            - (((int32_t)(q >> 16) - 32768) - fm_blep(q, d, lo, hi))) >> 1, g);
            ph += inc;
        }
        break;
#if FMINI_ALL_WAVES || defined(FMINI_HAS_SINE)
    case 6:                                             /* SIN: the sine table (bv_sine in SRAM), zero harmonics */
        for (i = 0; i < n; i++) {
            mix[i] = (mix[i] & keep) + mulq15(osc_sine(ph), g);
            ph += inc;
        }
        break;
#endif
#if FMINI_ALL_WAVES
    case 4:
        for (i = 0; i < n; i++) {
            uint32_t q = ph + 0x55555555u;
            mix[i] = (mix[i] & keep) + mulq15((((int32_t)(ph >> 16) - 32768) - fm_blep(ph, d, lo, hi)
                            - (((int32_t)(q >> 16) - 32768) - fm_blep(q, d, lo, hi))) >> 1, g);
            ph += inc;
        }
        break;
    default:
        for (i = 0; i < n; i++) {
            uint32_t q = ph + 0x1C71C71Cu;
            mix[i] = (mix[i] & keep) + mulq15((((int32_t)(ph >> 16) - 32768) - fm_blep(ph, d, lo, hi)
                            - (((int32_t)(q >> 16) - 32768) - fm_blep(q, d, lo, hi))) >> 1, g);
            ph += inc;
        }
        break;
#endif
    }
    *php = ph;
}

/* range of an oscillator in 1/16 semitones (LO: very low) */
FMINI_HOT static int32_t fmini_range16(uint32_t r)
{
    static const int16_t R[6] FMINI_RO_HOT = {-48 * 16, -24 * 16, -12 * 16, 0, 12 * 16, 24 * 16};
    return R[r % 6u];
}

static void fmini_note_on(track_t *t, voice_t *v)
{
    if (!v->env && !v->env_out) {                          /* from silence: the ladder and the contour from 0 */
        v->s[0] = v->s[1] = v->s[2] = v->s[3] = 0;
        v->s[4] = 0;
        v->s[7] = 0;
        if (t->p[P_E1] >= 96)                                         /* it will sing: a nudge to start from (the hardware has its own noise) */
            v->s[0] = (noise32(&fmini_nst[(uint32_t)(t - trk) % NTRK]) & 0x80000000u) ? 700 * 256 : -700 * 256;
        v->s[5] = (int32_t)(noise32(&fmini_nst[(uint32_t)(t - trk) % NTRK]) >> 20) - 2048;   /* the VCOs start a little apart: drift, cents * 256 */
        v->s[6] = (int32_t)(noise32(&fmini_nst[(uint32_t)(t - trk) % NTRK]) >> 20) - 2048;
    }
    v->s[7] = (int32_t)(1u << 24) | (v->s[7] & 0xFFFFFF);  /* the contour attacks from where it is */
}

/* the contour, once a block: stage 1 attack, 2 decay to the sustain, 3 release (the DECAY time); level Q23 */
FMINI_HOT static int32_t fmini_contour(const int16_t *p, voice_t *v, int32_t kr)
{
    uint32_t st = (uint32_t)v->s[7] >> 24;
    int32_t e = v->s[7] & 0xFFFFFF, sus = (int32_t)p[P_E5] << 16, k = (int32_t)ENV_EXP[p[P_E4] & 127];
    if (!v->gate && st && st != 3u)
        st = 3;
    switch (st) {
    case 1:
        {   /* the capacitor charges toward a level above full: a concave rise that ends in a corner, as in the Minimoog */
            int32_t step = (int32_t)(ENV_LIN[p[P_E3] & 127] >> 1), d = (int32_t)(((int64_t)((5 << 21) - e) * step * 824) >> 32);
            e += d < 1 ? 1 : d;
        }
        if (e >= (1 << 23)) {
            e = 1 << 23;
            st = 2;
        }
        break;
    case 2:
        e += mulq16(sus - e, (uint32_t)k);                  /* the DECAY time is the drop from the peak to the SUSTAIN level, whatever it is */
        break;
    case 3:
        e -= mulq16(e, (uint32_t)kr);                       /* the RELEASE: its own time (E4 when the preset has none) */
        break;
    default:
        break;
    }
    v->s[7] = (int32_t)(st << 24) | (e & 0xFFFFFF);
    return e >> 8;                                          /* Q15 */
}

/* a * k / 65536 rounded to the nearest (mulq16 floors: four stages of it leave a bias that a quiet, low ladder cannot sing against) */
static inline int32_t fmini_mulr(int32_t a, uint32_t k)
{
    return (int32_t)(((a >> 16) * (int32_t)k) + (int32_t)(((uint32_t)(a & 0xFFFF) * k + 32768u) >> 16));
}

/* The filter, after the Minimoog's (tools/fmini_filter.py has the laws and the reasoning, the CA-72 project's calibration the
 * measurements): four equal one-pole stages, each a differential pair (tanh in front), the last stage's output fed back to
 * the first through a lag pole (the emphasis network), solved without a delay in the loop (zero-delay feedback: each stage
 * is a trapezoidal integrator, G = g / (1 + g), and the feedback is found from the stages' states before the sample is
 * processed). The lag pole puts the loop's 180-degree point at 0.686 of the stage pole: the filter sings at 1.578 times
 * its -3 dB corner, and it sings when the feedback k reaches 2.92. The knobs and the pitch work in 1/16 semitones of the
 * singing pitch (MIDI x 16): CUTOFF is the dial -5 .. +5 (FMINI_CUT), the keyboard adds 1 V/oct from F (MIDI 41) at KBD 127,
 * the contour up to 6.3 octaves through the CA-72's AMOUNT taper (FMINI_CNTR); EMPHASIS is the dial 0 .. 10 (FMINI_K) with the hardware's passband loss (FMINI_TRIM). With
 * the mixer silent and EMPHASIS past 8 the ladder sings a sine at the singing pitch, 1 V/oct over the keyboard.
 * Q formats: signals +-32768 (tanh(1)); the states Q8 (a quiet ladder at a low cutoff moves less than a LSB a sample); G Q16; the prediction's coefficients c Q14; k Q12. */
FMINI_HOT static void fmini_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int16_t *p = t->p;
    const uint8_t *g = fmini_eff[(uint32_t)(t - trk) % NTRK].p;
    int32_t mix[CTL];
    int32_t env15, mod, lfo, vib, lc, p16, fine, k12, G16, gx16, c0, c1, c2, c3, inv14, kinv12, trim12, pair_off;
    int32_t l1 = 0, l2 = 0, l3 = 0, ln = 0, dr1, dr2, dr3;
    uint32_t hp = (uint32_t)(g[FG_SW2] & FT_HP) ? 1u : 0u;      /* the output: LP (the last stage) or HP ((1 - LP)^4 of the same stages) */
    uint32_t tr = (uint32_t)(t - trk) % NTRK, i, sw = g[FG_SW1];
    uint32_t inc1, inc2, inc3;
    int32_t s0 = v->s[0], s1 = v->s[1], s2 = v->s[2], s3 = v->s[3], sx = v->s[4];
    uint32_t ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2];
    if (n > CTL)
        n = CTL;
    env15 = fmini_contour(p, v, (int32_t)ENV_EXP[FMINI_FREL(t)]);

    /* modulation: the LFO (a square when FT_SQR) or noise held for the block, MOD deep */
    lfo = mulq15(t->lfo_val, t->lfo_fade);
    if (g[FG_SW2] & FT_SQR)
        lfo = lfo >= 0 ? 32767 : -32767;
    mod = mulq15(lfo, 32767 - (int32_t)g[FG_MMIX] * 258) + mulq15(fmini_mn[tr] << 1, (int32_t)g[FG_MMIX] * 258);
    mod = mulq15(mod, (int32_t)p[P_E6] * 258);                          /* the patch's MOD: Q15 of its depth */
    /* the mod wheel (CC1, t->mw) is the vibrato: the LFO on the pitch, +-1 semitone at full wheel, whatever MOD OSC is */
    vib = (mulq15(lfo, (int32_t)t->mw * 258) * 16) >> 15;

    /* oscillator pitches */
    p16 = m->pitch16 + vib + (sw & FS_MOSC ? (mod * 16) >> 14 : 0);    /* full depth: +-2 semitones */
    fine = m->fine + ((int32_t)g[FG_TUNE] - 64) * 237 / 64 + glo_tune_c * 237 / 100;   /* + the GLO TUNING (A 410..470) */
    {   /* the VCOs wander a few cents (temperature, the integrators): a slow random walk per oscillator, about +-2 cents */
        int32_t d1 = v->s[5], d2 = v->s[6];
        d1 += ((int32_t)(noise32(&fmini_nst[tr]) >> 20) - 2048 >> 6) - (d1 >> 11);
        d2 += ((int32_t)(noise32(&fmini_nst[tr]) >> 20) - 2048 >> 6) - (d2 >> 11);
        v->s[5] = d1;
        v->s[6] = d2;
        dr1 = d1 >> 8;
        dr2 = d2 >> 8;
        dr3 = (d1 - d2) >> 9;
    }
    inc1 = cents_inc(clamp(p16 + fmini_range16(g[FG_R1]), 0, 2047), dr1, fine);
    inc2 = cents_inc(clamp(p16 + fmini_range16(g[FG_R2]), 0, 2047), fmini_det(g, FG_DC2L) + dr2, fine);
    inc3 = cents_inc(clamp(p16 + fmini_range16(g[FG_R3]), 0, 2047), fmini_det(g, FG_DC3L) + dr3, fine);

    /* mixer levels: a squared curve */
    if (sw & FS_O1) l1 = (int32_t)(g[FG_L1] * g[FG_L1] * 2) + 0;
    if (sw & FS_O2) l2 = (int32_t)(g[FG_L2] * g[FG_L2] * 2);
    if (sw & FS_O3) l3 = (int32_t)(g[FG_L3] * g[FG_L3] * 2);
    if (sw & FS_NZ) ln = (int32_t)(g[FG_LN] * g[FG_LN] * 2);
    {   /* the first oscillator that runs writes the mix (keep 0); the others add (keep -1) */
        int32_t keep = 0;
        if (l1) {
            fmini_wave(g[FG_W1], &ph0, inc1, l1, mix, n, keep);
            keep = -1;
        } else
            ph0 += inc1 * n;
        if (l2) {
            fmini_wave(g[FG_W2], &ph1, inc2, l2, mix, n, keep);
            keep = -1;
        } else
            ph1 += inc2 * n;
        if (l3) {
            fmini_wave(g[FG_W3], &ph2, inc3, l3, mix, n, keep);
            keep = -1;
        } else
            ph2 += inc3 * n;
        if (!keep)                                      /* no oscillator: the mix starts at zero */
            for (i = 0; i < n; i++)
                mix[i] = 0;
    }
    if (ln)
        for (i = 0; i < n; i++)
            mix[i] += mulq15(fmini_nbuf[tr][i], ln);

    /* the singing pitch (MIDI x 16): the CUTOFF knob's dial, the contour, the keyboard, the modulation, the host's (LFO / matrix / ENV routings) */
    {
        int32_t kn = fmini_sm[tr][0], i0 = kn >> 16, fr = (kn >> 8) & 255;
        lc = FMINI_CUT[i0];
        if (i0 < 127)
            lc += ((FMINI_CUT[i0 + 1] - lc) * fr) >> 8;
    }
    lc += (m->cutoff * 55) >> 10;                                                                           /* the host's steps (1/14 octave) in 1/16 semitones */
    {                                                                                                           /* the contour: the CA-72's taper, up to 6.3 octaves */
        uint32_t ci = (uint32_t)fmini_sm[tr][2] >> 16, cf = ((uint32_t)fmini_sm[tr][2] & 0xFFFFu) >> 1;
        int32_t ctap;
        if (ci > 126u) { ci = 126u; cf = 32768u; }
        ctap = (int32_t)FMINI_CNTR[ci] + (int32_t)((((int32_t)FMINI_CNTR[ci + 1u] - (int32_t)FMINI_CNTR[ci]) * (int32_t)cf) >> 15);
        lc += (int32_t)(((int64_t)env15 * ctap * FMINI_CNTR_FULL16) >> 30);
    }
    lc += ((v->pitch_cur - FMINI_NOTE0 * 16) * (int32_t)g[FG_KBD] * 516) >> 16;                              /* the keyboard: 1 V/oct at 127, 0 V on F */
    if (sw & FS_MFLT)
        lc += (mod * 547) >> 15;                                                                            /* +-2.85 octaves at full depth */
    lc = clamp(lc, FMINI_GM0 * 16, FMINI_FOSC_MAX16);
    {   /* the stage pole G and the lag pole's from the tables (one entry a semitone, linear between), the feedback solved ahead */
        uint32_t ix = (uint32_t)((lc >> 4) - FMINI_GM0), fr = (uint32_t)lc & 15u, gq, gxq, g2, g3, g4, om;
        gq = FMINI_G[ix] + (uint32_t)(((int32_t)(FMINI_G[ix + 1] - FMINI_G[ix]) * (int32_t)fr) >> 4);
        gxq = FMINI_GX[ix] + (uint32_t)(((int32_t)(FMINI_GX[ix + 1] - FMINI_GX[ix]) * (int32_t)fr) >> 4);
        G16 = (int32_t)((gq + 128u) >> 8);
        gx16 = (int32_t)((gxq + 128u) >> 8);
        om = 65536u - (uint32_t)G16;
        g2 = ((uint32_t)G16 * (uint32_t)G16) >> 16;
        g3 = (g2 * (uint32_t)G16) >> 16;
        g4 = (g3 * (uint32_t)G16) >> 16;
        c3 = (int32_t)(om >> 2);                                   /* y4 = G^4 u + c0 s0 + c1 s1 + c2 s2 + c3 s3 */
        c2 = (int32_t)(((uint32_t)G16 * om) >> 18);
        c1 = (int32_t)((g2 * om) >> 18);
        c0 = (int32_t)((g3 * om) >> 18);
        {   /* EMPHASIS: the feedback gain k and the passband's loss, from the knob (Q16) */
            int32_t kn = fmini_sm[tr][1], i0 = kn >> 16, fk = (kn >> 8) & 255, den;
            k12 = FMINI_K[i0];
            trim12 = FMINI_TRIM[i0];
            if (i0 < 127) {
                k12 += ((FMINI_K[i0 + 1] - k12) * fk) >> 8;
                trim12 += ((FMINI_TRIM[i0 + 1] - trim12) * fk) >> 8;
            }
            den = 65536 + ((k12 * (int32_t)((((uint32_t)gxq >> 8) * g4) >> 16)) >> 12);        /* 1 + k Gx G^4: the loop around the whole sample */
            inv14 = (int32_t)((1u << 30) / (uint32_t)den);
            kinv12 = (k12 * inv14) >> 14;
        }
    }

    const int32_t amp0 = m->amp0;                      /* the voice's ramp (voice_amp), as a running sum below */
    uint32_t xa = 0, da = (uint32_t)(m->amp1 - m->amp0);
    pair_off = softclip(FMINI_PAIR_BIAS);
    for (i = 0; i < n; i++) {
        int32_t x = (mix[i] > (32767 << FMINI_LADDER_IN) ? (32767 << FMINI_LADDER_IN) : mix[i] < -(32767 << FMINI_LADDER_IN) ? -(32767 << FMINI_LADDER_IN) : mix[i]) >> FMINI_LADDER_IN, S, fbc, u, xin, v1, v2, v3, v4, y1, y2, y3, y4, w, o;   /* the mixer is linear (the CA-72's is) up to 12 dB over full scale, then clips hard: the shift is its headroom */
        S = (c0 * ((s0 + 128) >> 8) + c1 * ((s1 + 128) >> 8) + c2 * ((s2 + 128) >> 8) + c3 * ((s3 + 128) >> 8)) >> 14;   /* what the stages already hold */
        fbc = sx + fmini_mulr((S << 8) - sx, (uint32_t)gx16);              /* through the lag pole (Q8) */
        u = ((x * inv14) >> 14) - ((kinv12 * ((fbc + 128) >> 8)) >> 12);  /* the input less the feedback, the loop solved */
        xin = (pairb(u, pair_off)) << 8;                                              /* the first stage's input (Q8) */
        v1 = fmini_mulr(xin - s0, (uint32_t)G16);                          /* each stage is a differential pair: tanh in front of it */
        y1 = v1 + s0;
        s0 = y1 + v1;
        v2 = fmini_mulr((pairb((y1 + 128) >> 8, pair_off) << 8) - s1, (uint32_t)G16);
        y2 = v2 + s1;
        s1 = y2 + v2;
        v3 = fmini_mulr((pairb((y2 + 128) >> 8, pair_off) << 8) - s2, (uint32_t)G16);
        y3 = v3 + s2;
        s2 = y3 + v3;
        v4 = fmini_mulr((pairb((y3 + 128) >> 8, pair_off) << 8) - s3, (uint32_t)G16);
        y4 = v4 + s3;
        s3 = y4 + v4;
        w = fmini_mulr(y4 - sx, (uint32_t)gx16);                           /* the lag pole follows the output */
        sx += w + w;
        /* HP: the stages are one-pole lows H; (1 - H)^4 = 1 - 4H + 6H^2 - 4H^3 + H^4 on the stages' outputs (linear, the states as they are) */
        o = hp ? xin - 4 * y1 + 6 * y2 - 4 * y3 + y4 : y4;
        {   /* voice_amp with amp_at's ramp by its running sum (x = (amp1 - amp0) * i, one add a sample, mod 2^32 as the product) */
            int32_t xr = (int32_t)xa, amp = amp0 + ((xr + ((xr >> 31) & (CTL - 1))) >> CTL_LOG2);
            xa += da;
#ifdef FMINI_OUT                                 /* bobOS: the same product, not rounded to 1/4096 of full scale */
            (void)amp;
            FMINI_OUT(i, o, trim12);
#else
            out[i] += mulq15(mulq15((((o + 128) >> 8) * trim12) >> 12, amp), VOICE_FS) << (1 + FMINI_LADDER_IN);
#endif
        }
    }
    v->ph[0] = ph0;
    v->ph[1] = ph1;
    v->ph[2] = ph2;
    v->s[0] = s0;
    v->s[1] = s1;
    v->s[2] = s2;
    v->s[3] = s3;
    v->s[4] = sx;
}

