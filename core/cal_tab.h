/* SPDX-License-Identifier: GPL-3.0-only
 * Written by tools/loud.c (loud gen). Do not type in it. One gain a sound, steps of 0.25 dB. */
#pragma once
#define CAL_MACHINES 13
#define CAL_NR_SAMPLER 32
#define CAL_AT_SAMPLER 0
#define CAL_NR_KICK 8
#define CAL_AT_KICK 32
#define CAL_NR_SNARE 9
#define CAL_AT_SNARE 40
#define CAL_NR_CLAP 7
#define CAL_AT_CLAP 49
#define CAL_NR_HATS 12
#define CAL_AT_HATS 56
#define CAL_NR_CYMBAL 10
#define CAL_AT_CYMBAL 68
#define CAL_NR_TOM 8
#define CAL_AT_TOM 78
#define CAL_NR_PERC 13
#define CAL_AT_PERC 86
#define CAL_NR_BASS 37
#define CAL_AT_BASS 99
#define CAL_NR_SYNTH 16
#define CAL_AT_SYNTH 136
#define CAL_NR_JUNO 128
#define CAL_AT_JUNO 152
#define CAL_NR_STAB 20
#define CAL_AT_STAB 280
#define CAL_NR_FM 16
#define CAL_AT_FM 300
#define CAL_N 316
#define CAL_OFF {0, 32, 40, 49, 56, 68, 78, 86, 99, 136, 152, 280, 300, 316}
#define CAL_TAB { \
    /* SAMPLER */ -25,-25,-20,-23,-20,-19,-20,-23,-21,-19,-18,-23,-17,-18,-19,-23,-18,-17,-18,-24,-21,-20,-17,-20, \
        -19,-19,-18,-24,-23,-23,-15,-14, \
    /* KICK */ 2,0,0,0,0,1,0,0, \
    /* SNARE */ 1,1,7,1,1,1,1,1,1, \
    /* CLAP */ 4,1,3,1,13,19,19, \
    /* HATS */ 0,-2,0,-2,28,1,0,0,3,-2,-9,-3, \
    /* CYMBAL */ -2,-2,1,-2,-2,0,-3,-2,-1,-2, \
    /* TOM */ -5,-2,-2,-2,-2,-2,-2,-2, \
    /* PERC */ -8,6,-8,-8,6,-6,-4,-8,-8,-8,6,-8,-8, \
    /* BASS */ 3,3,4,3,19,12,7,6,0,3,4,7,3,3,4,5,-13,-5,-4,-9,-2,2,-2,-2, \
        -1,-16,-5,30,-9,-2,6,2,2,8,11,11,11, \
    /* SYNTH */ 9,14,15,3,2,-1,13,1,3,0,14,0,3,4,2,2, \
    /* JUNO */ 1,-34,-6,-15,2,14,0,-32,6,15,-7,20,29,5,0,-16,4,29,-9,11,-40,12,-3,13, \
        -6,13,30,28,-19,-3,-9,-2,-28,17,-7,0,-15,-4,-10,17,15,-10,-4,0,7,3,-18,-7, \
        -12,-6,-13,-28,1,-7,15,12,-25,-5,-8,3,-4,-4,10,-13,10,13,-20,1,-1,8,1,0, \
        0,1,20,17,2,8,13,5,1,10,3,-2,-30,-3,-26,0,-15,-1,-15,-4,3,-14,-1,-19, \
        27,-13,-24,-45,-21,10,18,-2,-14,20,29,-1,9,-10,-10,36,2,-29,-4,-7,0,32,-32,14, \
        22,19,-5,-5,-3,-10,-17,-8, \
    /* STAB */ -4,-26,-32,-26,-18,-24,-23,-6,-28,-30,-12,-15,-27,-26,-24,-33,-31,-32,-35,-30, \
    /* FM */ -4,9,2,13,-23,-23,-21,-15,-11,-25,-14,-14,-10,-17,12,14, \
}
