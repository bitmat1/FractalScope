# FRACTAL (FractalFm1): a guide for AI assistants and new contributors

FRACTAL is replacement firmware for the **M-VAVE FM-1** synthesizer. Its sound comes from fractal mathematics: a window
onto a fractal function is the oscillator's waveform. It is an app for
[fm1-base](https://github.com/charlesvestal/fm1-base) (which runs on
[felucca-bsp](https://github.com/hugelton/felucca-bsp)).

## Current state

- **v1 is done**. It builds and **runs on the owner's FM-1**, installed with M-Flasher. `README.md` is v1's manual; from v2 phase 1 the controls differ (see the note at its top and `docs/PLAN-V2.md` sections 3–4).
- **v2 is under way.** Phase 0 is done and was tried on the owner's FM-1: CPU peak 30 %, no xruns. Phase 1 (the
  21-page ring, long presses, LEDs, acceleration, the new header) is done and tried: "all working well". Phase 2
  (presets: 64 in 16 bank objects, the SAVE page, RANDOMIZE, backup) is done and tried: "all phase 2 tests have
  passed". Phases 3 and 4 (the sound pages, finer windows with fast rebuild paths, the modulation matrix) are done and
  tried ("all phase 3 and 4 tests passed"); the LFO → OSC:X glitch the owner heard has a fix (the gliding table fade)
  waiting for their ear. Phases 5 and 6 (pressed-notes ARP, recording, the HOME scope) and the owner's third request
  (the plan's Appendix D: a second oscillator with EDIT3/EDIT4/MIX pages, basic shapes, ARP order modes, footer
  modulation tracks, 16-letter names, the EDIT key fix, sound-only RANDOMIZE, SAVE held at power-on remakes presets
  1–32) and fourth request (Appendix E: REC arms with a press and clears to rests with a long one, SUSTAIN steps, the
  SEQ FUNCTION RECORD) are built and wait for the owner's report. Phase 7, re-planned by Appendix E as **four
  different engines**, one per slot in the owner's order: 1 FRACTAL, 2 STRING (Karplus–Strong), 3 CHAOS (strange
  attractors), 4 DRUMS (the plan's section 8 and its P7a–P7e checklist). **P7a** (the four-slot framework: ALGO,
  presets and pages per engine, slots 2–4 silent stubs) is built; the owner confirmed ALGO. **P7b STRING** (Karplus–
  Strong with a fractal pluck, EDIT1–EDIT5, the owner's strum for the ARP and SEQ on EDIT5), **P7c CHAOS** (strange
  attractors played in tune, the live orbit and the bifurcation picture) and **P7d DRUMS** (8 synthesized drums, the
  8-track grid with RECORD/GROOVE/EUCLID tracks, step and real-time recording) are built and wait for the owner's
  report. P7e's host side (19_together, level_check) is done; its CPU and by-ear parts wait for the owner's FM-1. P8 (README for v2, words, screenshots, fm1.toml) is done, except the `15_smooth` test. The owner's fifth request
  (**Appendix F**, P7f) is built and waits for their report: slots 1–3 now run **one engine**, FRACTAL, whose voices
  carry the string and the attractor as **layers** beside the oscillators (EDIT6 LAYERS .. EDIT12 ORBIT, 31 pages in
  the ring); DRUMS gained SHAPE and COLOR pages (six values per drum); every slot has 32 presets (16 factory, 16
  INIT, banks in objects 2–33). Memory is tight: ~10.5 KB of pool (the build wants 8 KB spare) and ~7 KB of RAM
  left; free memory before adding anything (plan section 10 and Appendix F.5). Read [`docs/PLAN-V2.md`](docs/PLAN-V2.md) before changing anything. It has:
  - the owner's request (Appendix A)
  - the specification
  - the decisions and open questions
  - the memory and CPU budgets
  - the phases, with a checklist and a build log to keep up to date
- `PLAN.md` is v1's research and design: the hardware, the other open FM-1 firmware projects, the fractal maths.
- When you finish a piece of v2, tick its box in `docs/PLAN-V2.md` section 13 and add the device build's memory
  numbers to the build log.

## Layout

| Path | What |
| --- | --- |
| `app/params.[ch]` | The parameter registry: every control value by stable ID (never renumber), its range, format, random range, modulation class and scope. Included by `app.c`. |
| `app/presets.[ch]` | The stored preset (`preset_t`, by registry ID), banks, INIT, the factory names and the random draw (first run and RANDOMIZE). Included by `app.c`. |
| `app/app.c`, `app/app.h` | The app: settings, pages, input, drawing, the fractal jobs, the fm1-base contract (`app_init`, `app_render`, `app_frame`, ...). A **unity build**: fm1-base's `device/unity.c` includes `app.h`, then the platform, then `app.c`. |
| `app/dsp/fractal.[ch]` | The 8 fractal functions and the window model (`fr_view_t`, `fr_prep`, `fr_raw_block`, `fr_measure`, `fr_finish`) |
| `app/dsp/chaos.h` | The four strange attractors (header only: the voices and the screen's pictures integrate the same flows) |
| `app/dsp/synth.[ch]` | Voices with three layers (oscillators, int16 string line, attractor) and the drums, mip-mapped tables (crossfaded on a swap), two ADSRs, SVF filter types, two LFOs, clock, ARP/SEQ playback, the matrix's per-voice and per-slot destinations, chorus, int16 delay. Runs in the audio interrupt. |
| `app/dsp/music.[ch]` | Scales, quantising, ARP note choice, SEQ generation |
| `app/dsp/fmath.h` | Freestanding float maths (the device has no libm): sin, exp2, log2, pow, tan, soft clip, hash |
| `app/fm1.toml` | fm1-base build settings (`o2 = ["dsp/*.c"]`: the DSP compiles at -O2 outside the unity build) |
| `app/words.tsv` | Screen-reader words |
| `host/` | **Our own host harness**: `sim.c` stubs the platform and draws the screen. It runs `host/tests/*.txt` scripts and writes PNG screenshots and WAV recordings. `audio_check.py` measures pitch and aliasing; `fx_check.py` the filter types, chorus, delay and matrix (9_fx, 10_matrix); `string_check.py`, `chaos_check.py` and `drum_check.py` the engines (16_string, 17_chaos, 18_drums). |
| `docs/img/` | Screenshots for the README (copied from `build/host/`) |
| `base/` | (gitignored) an fm1-base checkout: `git clone --recursive https://github.com/charlesvestal/fm1-base base` |

## Build and test

```sh
# host harness (any Linux/macOS with a C compiler, Python 3 + Pillow, numpy for the audio checks)
git clone --recursive https://github.com/charlesvestal/fm1-base base     # once
FM1_BASE=base host/run.sh            # builds build/host/sim from the real app code, runs every test, exit 0 = pass

# device firmware: app/build/fractal.fwsc
base/tools/setup_toolchain.sh        # once: JieLi toolchain + AC79 SDK files into base/.toolchain, and base/.venv
./build.sh                           # Linux x86-64 natively; macOS through Docker/podman (must be running)
```

- `build.sh` uses `base/.venv/bin/python`, which has Pillow. `PYTHON=...` overrides it.
- The build prints the image, RAM and pool sizes, and runs checks: no 64-bit multiply inlined beside a load, no
  soft-double routines, register access only through felucca-bsp. **All checks must say `ok`.**
- The owner installs `app/build/fractal.fwsc` with **M-Flasher** (or `base/tools/fm1_install.py`, which needs `mido`
  and `python-rtmidi`). You cannot test on hardware yourself. Give the owner a short list of what to try and wait for
  their report. **Never say something works on the FM-1 until they confirm it.**
- Cloud sessions: the JieLi toolchain host (`pkgman.jieliapp.com`) and gitee have been blocked by the network proxy
  before. If so, test on the host harness, run `cc -fsyntax-only` against fm1-base's `host/plat_host.c`, and let the
  owner run the device build on their Mac.

## Hard constraints: the device will crash or misbehave if these are broken

1. **No 64-bit integer multiplies.** The pi32v2 core corrupts registers when an inlined 64-bit multiply sits beside a
   16-bit load (felucca-bsp `docs/CPU.md`; the build checks). Use `float` and 32-bit integers only. No `int64_t`
   maths, and no `double`: the FPU is single precision, and `double` pulls in slow soft-float. Write float literals
   with `f`.
2. **No libm, no malloc, no stdio.** Use `fmath.h`. Allocate statically. Put big buffers in the RAM pool with
   `PLAT_POOL`.
3. **The audio interrupt (`app_render` → `synth_render`)** must never block, touch flash, draw, or call `plat_store_*`.
   It may read parameters the main loop wrote: single words, or structs read once per chunk. The main loop talks to
   it through the SPSC event ring (`synth_event`). A finished table is published by swapping a pointer
   (`syn_set_osc`).
4. **Heavy work runs in the main loop, sliced.** Fractal tables are evaluated 32 points at a time in `jobs_run()`
   within a time budget, so the screen and keys stay responsive.
5. **Budgets** (v1 device build):
   - image 128 KB
   - RAM `.data+.bss` 43.6 of 96 KB
   - pool 165 of 336 KB
   - one audio block = 256 frames at 44.1 kHz = **5.8 ms**

   Render CPU load on the FM-1 has **not been measured yet** (v2 phase 0 adds a meter). The host's timing means nothing
   for the device.
6. **The store** (`plat_store_load/save`):
   - at most 3,840 bytes per object (`PLAT_STORE_MAX`)
   - each object has an A/B sector pair at its `APP_STORE_MAP` offset, in the data area 0x97000..0xDFFFF
   - **object numbers are stored in flash, so never renumber them**: `OBJ_SETTINGS = 0`, `OBJ_PANEL` is the
     platform's, objects 2..33 the preset banks, 8 per slot (`bank_obj`: 2..17 at 0xBC000..0xDBFFF, 18..29 at
     0xA4000..0xBBFFF, 30..33 at 0x9C000..0xA3FFF)
   - an erase silences the sound for 8–17 ms unless `FM1B_ERASE_SLICED` is set
   - stored layouts carry a magic and a size, and must load older versions or ignore them safely
7. **Screen:** 240×240 RGB565. The canvas API is `cv_*` from fm1-base. Fonts: `FONT_T/XS/S/B/M/L`. The layout is a top
   band of 38 px, a main area of 164 px, and a footer of 38 px with 4 cells, one per knob K1–K4.
8. **Keys:** 27 keys, and key 0 = F3 = MIDI 53. Buttons: `B_FX B_SEL B_ENV B_LFO B_EDIT B_GLO B_HOME B_SAVE B_ARP
   B_SEQ B_PLAY B_REC B_OCTDN B_OCTUP`. Encoders: SELECT, ALGO, PRESET, K1–K4 (`plat_enc`). The full platform API is
   in fm1-base `include/plat.h`. Read it rather than guessing.

## Conventions

- C (gnu99). The host harness compiles with `-Wall -Wextra -Werror`, and the device with `-Os -Wall`. Keep both free
  of warnings.
- Every source file starts with `/* SPDX-License-Identifier: MPL-2.0 */`. The licence is MPL-2.0.
- Comments say what a value means and its units, as in the existing code.
- Each feature gets host tests (`host/tests/N_name.txt`; the script commands are listed at the top of `host/sim.c`).
  Keep `audio_check.py` passing: pitch within 10 cents, off-harmonic energy below −30 dB.
- After a change to a screen, regenerate the screenshots and look at them, then copy the README's into `docs/img/`.
- Commit messages: a short summary line, then what and why.
