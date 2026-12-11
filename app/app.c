/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: the app. A window onto a fractal function is the oscillator's waveform; the LFO, the arpeggiator and the
 * sequencer each have a window of their own; a scale keeps what they generate in key.
 *
 * K1 ZOOM, K2 X (left / right), K3 Y (up / down), K4 FUNCTION on every fractal page; SELECT MORPH, ALGO DETAIL,
 * PRESET EDGE. Part of fm1-base's unity build (device/unity.c, host/plat_host.c): the platform (gfx.c, announce.c,
 * lib/touch.c) is in scope. The DSP (the dsp directory) is compiled apart at -O2 (fm1.toml o2).
 *
 * Everything a sound is lives in a slot (slot_t here, syn_par[]/syn_pat[] in the engine): NSLOTS running instruments,
 * one of them edited (ed_slot). v1 has one (NSLOTS 1); docs/PLAN-V2.md phase 7 makes it 4. */
#include "dsp/fmath.h"
#include "dsp/fractal.h"
#include "dsp/music.h"
#include "dsp/synth.h"
#include "params.h"
#include "params.c"                      /* (the unity build: fm1-base compiles app.c alone) */
#include "presets.h"
#include "presets.c"

/* the app in parts, in this order (each sees the ones before it) */
#include "slots.c"
#include "settings.c"
#include "banks.c"
#include "sequences.c"
#include "jobs.c"
#include "ui.c"
#include "input.c"
#include "song.c"
#include "library.c"
#include "midi.c"
#include "sysex.c"
#include "draw.c"
#include "contract.c"
#include "intro.c"
#include "saver.c"
#include "frame.c"
#include "host.c"
