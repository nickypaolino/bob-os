/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP 3's SPEAKER (isod89, GPL-3.0, github.com/isod89/sloop3-fm1 c49c4b9, engine/sound.c: drum_speaker and master_pre's
 * low cut), its sums as published, in mono: the FM-1's speaker is one, and small. What it cannot play of a kick (50 Hz)
 * comes back as its harmonics, and what it cannot play at all is taken out before the limiter. */
#pragma once
typedef struct { f32 l1, l2, h1, h2, a, b; } Speaker;
H1_INL f32 spk_flush(f32 x) { return absf(x) < 1.0e-12f ? 0.0f : x; }
/* e: what to add for the low drums in m. "the low band (two poles at 140 Hz) rectified and softly limited (its 2nd,
 * 4th... harmonics), its own lows taken out (two poles at 120 Hz)" */
H1_INL void spk_drums(Speaker *s, const f32 *m, f32 *e, int n)
{
    f32 l1 = s->l1, l2 = s->l2, h1 = s->h1, h2 = s->h2;
    int i;
    for (i = 0; i < n; i++) {
        f32 x, hh;
        l1 += 0.0197f * (m[i] - l1); l2 += 0.0197f * (l1 - l2);
        x = 2.0f * absf(l2); hh = 0.5f * x / (1.0f + x);
        h1 += 0.0170f * (hh - h1); h2 += 0.0170f * (h1 - h2);
        e[i] = 5.0f * (hh - h2);
    }
    s->l1 = spk_flush(l1); s->l2 = spk_flush(l2); s->h1 = spk_flush(h1); s->h2 = spk_flush(h2);
}
/* "the small speaker: two one-pole high-passes" */
H1_INL void spk_cut(Speaker *s, f32 *m, int n)
{
    f32 a = s->a, b = s->b;
    int i;
    for (i = 0; i < n; i++) {
        f32 x;
        a += (m[i] - a) * (1.0f / 64.0f); x = m[i] - a;
        b += (x - b) * (1.0f / 64.0f); m[i] = x - b;
    }
    s->a = spk_flush(a); s->b = spk_flush(b);
}
