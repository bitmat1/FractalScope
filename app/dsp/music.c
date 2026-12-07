/* SPDX-License-Identifier: MPL-2.0 */
#include "music.h"

const char *const SCALE_NAME[NSCALES] = {"CHROMATIC", "MAJOR", "MINOR", "DORIAN", "PHRYGIAN", "LYDIAN", "MIXOLYDIAN",
                                         "LOCRIAN", "HARM MINOR", "MEL MINOR", "MAJ PENTA", "MIN PENTA", "BLUES",
                                         "WHOLE TONE", "HIRAJOSHI", "IN SEN",
                                         /* v2 phase 3: 24 more (docs/PLAN-V2.md section 6.7) */
                                         "HARM MAJOR", "DBL HARM", "HUNG MINOR", "HUNG MAJOR", "PHRYG DOM", "NEAP MINOR",
                                         "NEAP MAJOR", "LYD DOM", "LYD AUG", "ALTERED", "DIM HW", "DIM WH",
                                         "AUGMENTED", "BEBOP DOM", "BEBOP MAJ", "PROMETHEUS", "ENIGMATIC", "PERSIAN",
                                         "KUMOI", "IWATO", "PELOG", "EGYPTIAN", "YO", "RYUKYU"};
const char *const NOTE_NAME[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

static const uint8_t LEN[NSCALES] = {12, 7, 7, 7, 7, 7, 7, 7, 7, 7, 5, 5, 6, 6, 5, 5,
                                     7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 8, 8, 6, 8, 8, 6, 7, 7, 5, 5, 5, 5, 5, 5};
static const uint8_t IV[NSCALES][12] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11},
    {0, 2, 4, 5, 7, 9, 11},
    {0, 2, 3, 5, 7, 8, 10},
    {0, 2, 3, 5, 7, 9, 10},
    {0, 1, 3, 5, 7, 8, 10},
    {0, 2, 4, 6, 7, 9, 11},
    {0, 2, 4, 5, 7, 9, 10},
    {0, 1, 3, 5, 6, 8, 10},
    {0, 2, 3, 5, 7, 8, 11},
    {0, 2, 3, 5, 7, 9, 11},
    {0, 2, 4, 7, 9},
    {0, 3, 5, 7, 10},
    {0, 3, 5, 6, 7, 10},
    {0, 2, 4, 6, 8, 10},
    {0, 2, 3, 7, 8},
    {0, 1, 5, 7, 10},
    {0, 2, 4, 5, 7, 8, 11},
    {0, 1, 4, 5, 7, 8, 11},
    {0, 2, 3, 6, 7, 8, 11},
    {0, 3, 4, 6, 7, 9, 10},
    {0, 1, 4, 5, 7, 8, 10},
    {0, 1, 3, 5, 7, 8, 11},
    {0, 1, 3, 5, 7, 9, 11},
    {0, 2, 4, 6, 7, 9, 10},
    {0, 2, 4, 6, 8, 9, 11},
    {0, 1, 3, 4, 6, 8, 10},
    {0, 1, 3, 4, 6, 7, 9, 10},
    {0, 2, 3, 5, 6, 8, 9, 11},
    {0, 3, 4, 7, 8, 11},
    {0, 2, 4, 5, 7, 9, 10, 11},
    {0, 2, 4, 5, 7, 8, 9, 11},
    {0, 2, 4, 6, 9, 10},
    {0, 1, 4, 6, 8, 10, 11},
    {0, 1, 4, 5, 6, 8, 11},
    {0, 2, 3, 7, 9},
    {0, 1, 5, 6, 10},
    {0, 1, 3, 7, 8},
    {0, 2, 5, 7, 10},
    {0, 2, 5, 7, 9},
    {0, 4, 5, 7, 11},
};

static int sc(int s) { return s < 0 || s >= NSCALES ? 0 : s; }
static int mod12(int v) { return ((v % 12) + 12) % 12; }
static int floordiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

int scale_len(int scale) { return LEN[sc(scale)]; }

int scale_has(int scale, int root, int midi)
{
    int s = sc(scale), pc = mod12(midi - root), i;
    for (i = 0; i < LEN[s]; i++)
        if (IV[s][i] == pc)
            return 1;
    return 0;
}

int scale_note(int scale, int degree)
{
    int s = sc(scale), n = LEN[s], oct = floordiv(degree, n);
    return 12 * oct + IV[s][degree - oct * n];
}

int scale_quantize(int scale, int root, int midi)
{
    int d;
    for (d = 0; d < 12; d++) {
        if (scale_has(scale, root, midi - d))
            return midi - d;
        if (scale_has(scale, root, midi + d))
            return midi + d;
    }
    return midi;
}

int scale_degree(int scale, int root, int base, int midi)
{
    int s = sc(scale), n = LEN[s], rel = midi - base, oct, pc, i, idx = 0;
    (void)root;
    oct = floordiv(rel, 12);
    pc = rel - 12 * oct;
    for (i = 0; i < n; i++)
        if (IV[s][i] <= pc)
            idx = i;
    return oct * n + idx;
}

void mus_roughness(const float *buf, int n, int steps, float *rough)
{
    int s, i;
    for (s = 0; s < steps; s++) {
        int i0 = s * n / steps, i1 = (s + 1) * n / steps;
        float r = 0.0f;
        for (i = i0 + 1; i < i1; i++) {
            float d = buf[i] - buf[i - 1];
            r += d < 0.0f ? -d : d;
        }
        rough[s] = r;
    }
}

int mus_arp_index(float v, int pool)
{
    int i;
    if (pool <= 1)
        return 0;
    i = (int)((v + 1.0f) * 0.5f * (float)pool);
    return i < 0 ? 0 : i >= pool ? pool - 1 : i;
}

void mus_seq_build(const float *v, const float *rough, int steps, int range_oct, int scale, int density,
                   int8_t *deg, uint8_t *gate, uint8_t *vel)
{
    int i, j, total = range_oct * scale_len(scale), half = total / 2, on;
    if (steps > MUS_MAX_STEPS)
        steps = MUS_MAX_STEPS;
    on = (steps * density + 50) / 100;
    if (density > 0 && on < 1)
        on = 1;
    for (i = 0; i < steps; i++) {
        float x = v[i] * (float)half;
        int d = (int)(x + (x < 0.0f ? -0.5f : 0.5f));
        int rank = 0;                  /* steps rougher than this one (ties: the earlier step wins) */
        deg[i] = (int8_t)(d < -half ? -half : d > half ? half : d);
        for (j = 0; j < steps; j++)
            if (rough[j] > rough[i] || (rough[j] == rough[i] && j < i))
                rank++;
        gate[i] = (uint8_t)(rank < on);
        vel[i] = (uint8_t)(127 - (rank * 60) / (steps > 1 ? steps - 1 : 1));
    }
}

static int converge(uint32_t q, int n) { return (q & 1u) ? n - 1 - (int)(q >> 1) : (int)(q >> 1); }

int mus_arp_order(int order, uint32_t k, int n)
{
    uint32_t q;
    if (n <= 1)
        return 0;
    q = k % (uint32_t)n;
    switch (order) {
    case 0: return (int)q;
    case 1: return n - 1 - (int)q;
    case 2:                            /* up then down, the ends once */
        q = k % (uint32_t)(2 * n - 2);
        return q < (uint32_t)n ? (int)q : 2 * n - 2 - (int)q;
    case 3: return converge(q, n);
    case 4: return converge((uint32_t)n - 1u - q, n);
    default: {                         /* random (the same note twice running only rarely) */
        uint32_t h = k * 0x9E3779B9u, a, b;
        h ^= h >> 15;
        h *= 0x2C1B3C6Du;
        h ^= h >> 12;
        a = h % (uint32_t)n;
        b = (k - 1u) * 0x9E3779B9u;
        b ^= b >> 15;
        b *= 0x2C1B3C6Du;
        b ^= b >> 12;
        b %= (uint32_t)n;
        return (int)(k && a == b ? (a + 1u) % (uint32_t)n : a);
    }
    }
}
