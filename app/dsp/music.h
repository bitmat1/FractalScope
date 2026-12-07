/* SPDX-License-Identifier: MPL-2.0 */
/* Scales and the generated parts' note logic: the sequencer's degrees and gates, built from a fractal window. */
#pragma once
#include <stdint.h>

#define NSCALES 40
#define MUS_MAX_STEPS 32

extern const char *const SCALE_NAME[NSCALES];
extern const char *const NOTE_NAME[12];

int scale_len(int scale);
int scale_has(int scale, int root, int midi);           /* the note is in the key */
int scale_note(int scale, int degree);                  /* semitones above the root of a degree (any sign) */
int scale_quantize(int scale, int root, int midi);      /* the nearest note in the key (ties go down) */
int scale_degree(int scale, int root, int base, int midi);   /* the degree at or below midi, counted from base */

/* The sequencer's steps from the fractal: v[i] (-1..1, the window sampled at each step's centre) picks a degree over
 * range octaves around the root; rough[i] (the curve's variation inside the step) ranks the steps, and the roughest
 * density % of them play (the rest are rests), the roughest loudest. */
void mus_seq_build(const float *v, const float *rough, int steps, int range_oct, int scale, int density,
                   int8_t *deg, uint8_t *gate, uint8_t *vel);
/* the variation of buf[0..n) inside each of steps equal slices */
void mus_roughness(const float *buf, int n, int steps, float *rough);
/* the arpeggiator's pick: v (-1..1) into a pool of size pool */
int mus_arp_index(float v, int pool);
/* the usual orders through a pool of n (low to high), step k: 0 up, 1 down, 2 up-down, 3 converge (outside in),
 * 4 diverge (inside out), 5 random */
int mus_arp_order(int order, uint32_t k, int n);
