# Developing FractalScope: notes for humans and AI assistants

This page is for anyone who wants to change FractalScope, fix it or build it themselves. The user manual is
[MANUAL.md](MANUAL.md); the [README](../README.md) is its short version. [`CLAUDE.md`](../CLAUDE.md) at the top of the repository is the short brief that AI coding
assistants read first; this page explains the same rules in more depth. [`docs/PLAN-V2.md`](PLAN-V2.md) has the
history: the changes appendix by appendix (Appendices A–S), the specification, the decisions and the memory and CPU
budgets.

## What you need

| To do | You need |
| --- | --- |
| Run the tests and see the screens | a C compiler (clang or gcc), Python 3 with Pillow and numpy, and an fm1-base checkout |
| Build firmware for the FM-1 | as above, plus JieLi's toolchain (Linux x86-64, or a Mac with Docker Desktop or podman) |
| Build the `.rfm1` (the browser simulator, RemoteFM1, FM1VST) | as for the tests, plus [Emscripten](https://emscripten.org/docs/getting_started/downloads.html) (`emcc` on the PATH: `source ~/emsdk/emsdk_env.sh`) |
| Install it | M-Flasher, fm1-base's web installer, or `base/tools/fm1_install.py` (needs `mido` and `python-rtmidi`) |

```sh
git clone https://github.com/bitmat1/FractalScope
cd FractalScope
git clone --recursive https://github.com/charlesvestal/fm1-base base   # gitignored; the platform and fonts
FM1_BASE=base host/run.sh                                            # every host test; exit 0 = all pass
base/tools/setup_toolchain.sh                                        # once: the JieLi toolchain and SDK files
./build.sh                                                           # -> app/build/fractalscope.fwsc
./build.sh --rfm1                                                    # -> app/build/rfm1/fractalscope-dev+COMMIT.rfm1
```

The `.rfm1` is fm1-base's host simulator of the app compiled to WebAssembly behind the community's `fm1core` ABI
(fm1-base `tools/build.py --rfm1`): it runs in the [FM-1 Browser Simulator](https://github.com/jakehandy/fm1-browser-simulator)
(drop the file on the page, or `?fw=URL`), RemoteFM1 for iOS and FM1VST. Its manifest comes from `app/fm1.toml`
(`author`, `repo`, `licence`, `credits`; `rfm1_memory_mib`, default 8, is enough). The simulator's own headless check
boots it: `node tests/run.js app/build/rfm1/*.rfm1` in a checkout of the simulator. It runs the FM-1's code, not the
FM-1: it says nothing about the device's CPU load.

`build.sh` prints the image, RAM and pool sizes and runs checks. **Every check must say `ok`.** It uses
`base/.venv/bin/python` (with Pillow); `PYTHON=...` overrides it. On a Mac it runs the toolchain in a linux/amd64
container. If JieLi's server or gitee is unreachable, you can still run the host tests and
`cc -fsyntax-only` against fm1-base's `host/plat_host.c`.

## How the code is put together

FractalScope is an app for [fm1-base](https://github.com/charlesvestal/fm1-base), which runs on
[felucca-bsp](https://github.com/hugelton/felucca-bsp). fm1-base owns boot, the screen, keys, encoders, USB, MIDI,
the flash store and the audio DMA; the app fills in a small contract (`app_init`, `app_ui_init`, `app_frame`,
`app_render`, `app_overload`, ...). The full platform API is fm1-base's `include/plat.h`: read it rather than guess.

| File | What it holds |
| --- | --- |
| `app/app.c`, `app/app.h` | Everything above the sound. A **unity build**: fm1-base's `device/unity.c` includes `app.h`, the platform, then `app.c`, which includes `params.c`, `presets.c` and then (v3) its parts in order, each seeing the ones before it: `slots.c`, `settings.c`, `banks.c` (with `factory.c`), `sequences.c`, `jobs.c`, `ui.c`, `input.c`, `song.c`, `library.c`, `midi.c`, `sysex.c`, `draw.c`, `contract.c`, `intro.c`, `saver.c`, `frame.c`, `host.c`. A function used before its part needs a prototype near the top of an earlier part (see `ui.c`'s) |
| `app/params.[ch]` | The **parameter registry**: every value by a stable ID, its range, default, format, random range, modulation class and scope (preset, global, window) |
| `app/presets.[ch]` | The stored preset (956 bytes since Appendix N, FRB4), banks of 4, INIT, names, the random draw, the older layouts' conversions |
| `app/factory.c` | Slots 1-3's named factory sounds (Appendix R): one recipe string each, `NAME\|KEY=VALUE ...` over INIT; to change a sound, edit its tokens (the keys are listed at the top of the file) and run `36_named`, whose `fac_bad` check fails on any token that doesn't read |
| `app/dsp/fractal.[ch]` | The 17 functions and the window model (`fr_view_t`, 20 bytes) |
| `app/dsp/synth.[ch]` | The audio engine: voices with four oscillators, the drums, envelopes, filters, LFOs (and the Lorenz CHAOS LFO), clock, ARP and SEQ playback, the matrix, DIST, COMP, chorus, delay |
| `app/dsp/music.[ch]` | Scales, quantising, ARP orders, SEQ degrees |
| `app/dsp/fmath.h` | Float maths without libm: sin, exp2, log2, pow, tan, soft clip, hash |
| `app/fm1.toml` | fm1-base's build settings (name, package identity, `o2 = ["dsp/*.c"]`: the DSP at -O2 outside the unity build) |
| `app/words.tsv` | Words for fm1-base's screen reader: on-screen text, then what to say |
| `host/` | The host harness: `sim.c` stubs the platform, draws the screen and runs scripts in `host/tests/`; the `*_check.py` scripts measure the recordings; `sysex_check.js` checks the web editor's codec against the firmware's dumps |
| `web/editor/` | The web editor and librarian (Appendix P): `fractal.js` the SysEx protocol and the stored preset, `editor.js` the page, `fractal_data.js` the firmware's tables (`web/fractalscope-editor.html` is all of it as one page, made by `python3 host/bundle_editor.py`), written by the harness (`build/host/sim host/web_data.txt web/editor`) |

**Two threads of work.** The **audio interrupt** (`app_render` → `synth_render`) renders 256 frames at 44.1 kHz
(5.8 ms) in chunks of 32. The **main loop** (`app_frame`, about 60 times a second) handles input, drawing and the
fractal jobs. They talk through:

- an SPSC event ring (`synth_event`) for notes and transport;
- parameter structs (`syn_par[slot]`), which the main loop writes and the render reads as single words or once per chunk;
- table pointers swapped when a new table is ready (`syn_set_osc`, `syn_set_lfo`);
- status the render writes and the screen reads (`syn_st`, `syn_info`).

**Fractal tables are built in the main loop**, 32 points at a time within a time budget (`jobs_run`), mip-mapped and
cross-faded in the render, so editing never blocks the screen or the sound.

**Pages** are a ring (`PG[]` in `ui.c`, the `PG_*` enum, `GROUP[]` for the buttons). Each page has four footer
controls: a registry ID, or a negative `C_*` code for special controls (window values, the matrix, the SAVE page...).
`pgp()` swaps in DRUMS' own pages; `pg_ok()` says which pages an engine has.

## The hard rules: break these and the FM-1 crashes or misbehaves

1. **No 64-bit integer multiplies, no `double`.** The pi32v2 core corrupts registers when an inlined 64-bit multiply
   sits beside a 16-bit load (felucca-bsp `docs/CPU.md`; the build checks). The FPU is single precision, and `double`
   pulls in slow soft-float. Use `float` with `f` literals and 32-bit integers.
2. **No libm, no malloc, no stdio** on the device. Use `fmath.h`, allocate statically, put big buffers in the RAM
   pool with `PLAT_POOL`.
3. **The audio interrupt never blocks**, touches flash, draws or calls `plat_store_*`. Anything heavy goes to the
   main loop, sliced.
4. **Render code in RAM.** Five hot functions (`str_run`, `cha_run`, `tab_chunk`, `drum_track`, `slot_out`) are
   `PLAT_RAM_CODE` and called through `PLAT_FAR(fn)`. RAM code may only call RAM code, so every helper they use must
   be `always_inline` (`F_AI`/`F_AIX` in `fmath.h`; `#define F_ALL_INLINE` before including it in `synth.c`). A
   missing one shows up as a link error ("relocation truncated to fit") or a failed `ramcode` check.
5. **Budgets** (the last device build): image 254,832 B; RAM `.data+.bss` 86,380 of 98,304 B; pool 327,396 of
   344,064 B (the build wants 8 KB spare); RAM code 19,796 of 32,768 B. With all four slots and the drums playing,
   the owner's FM-1 measured 76–78 % of the audio budget (GLO3's meter). Keep an eye on all of these.
6. **The store** (`plat_store_load/save`): at most 3,840 bytes an object. Object numbers are written in flash:
   **never renumber them** (`OBJ_SETTINGS` 0, `OBJ_PANEL` 1 the platform's, 2–33 the preset banks, 8 per slot,
   `bank_obj()`, 34–35 the sequence library, `OBJ_SEQ0`). Every stored layout carries a magic and a size, and must load older versions or ignore them
   safely. A flash erase silences the sound for 8–17 ms.
7. **Screen**: 240 × 240 RGB565, drawn with fm1-base's `cv_*` canvas, which holds at most 240 × 82 pixels at once
   (`APP_CANVAS_PX`). The main area is drawn in two halves (`main_halves`, `cv_pass2`); full-screen drawing goes in
   bands (see the intro). Layout: a 38 px header, a 164 px main area, a 38 px footer of four cells (K1–K4).

## Parameter IDs: the rule that bites

A preset stores its values **by registry ID**, and the settings object stores the globals by ID. So:

- **Never renumber or reorder** the `P_*` enum in `params.h`. New IDs go at the end.
- A preset has room for **326 values** (`PRE_MAXVALS`), and `NPARAM` is 326: the layout (FRB5: 956 bytes, 4 to a
  bank, 3,832 of 3,840 bytes, 16 rows of 3 bytes) leaves **8 bytes a bank**. **v3 freed three IDs, 322–324**
  (`P_SPARE1`..`P_SPARE3`, page `OLD`): use those first.
- **v3 reads no older layout** (Appendix X): there are no conversions. If a later change has to alter a stored
  layout, decide with the owner whether to convert or to break again, and say so in the manual. A reused ID needs
  its old stored values reset (raise `PRE_VERSION` for a preset value; for a global, change the settings' layout).
- IDs were **renamed in place** for v3 (`P_FENV` → `P_E3A`, `P_W4_0` → `P_WL3_0`, OSC4's → `P_MOD1`..`P_MOD4`, the
  FX CHAIN at 312–315): the number is what is stored, the name only says what it is now.
- `docs/PARAMS.md` is generated from the registry; regenerate it after a change (see below).

## Recipes

**A new control on an existing page.** Add (or reuse) the registry entry in `params.c` with its range, default,
format and scope; put its ID in the page's `ctl[]`; apply it in `slot_apply()` (a preset value, into `syn_par`) or
read `glob[]` (a global); add a host test; add any new on-screen words to `words.tsv`.

**A new page.** Add a `PG_*` value to the enum (the pages are numbered by position, so every test's `expect page N`
after it moves: update them), its `PG[]` entry in `ui.c`, its button group's count in `GROUP[]`, a draw function in
`draw_main_area()` (`draw.c`), the timed redraw list in `frame.c` if it animates, and its place in the manual's page
list. The ring is 41 pages since v3.1 (HOME4 MACROS is page 3, SEQ ALL SONGS 11, FX CHAIN 14, FX1–FX4 15–18). FX1–FX4
are the chain's places: `pgp` gives each the page of the effect in it (`FXPG` in `ui.c`, `page_fx`), and `pg_ok`
passes over an empty one, so a test that visits them fills the places first on FX CHAIN.

**A new oscillator function.** Functions are stored in presets by their number in the `FR_*` enum, so inserting
one renumbers every function after it in every saved preset. Either add it at the end (before `FR_NFUNC`; it is then
an oscillator's only, like STRING and CHAOS, since windows of other kinds take `0 .. FR_NWIN-1`) or add a preset
conversion with a new `PRE_VERSION`. Then `FR_NAME`, `FR_SHORT`, `fr_zoom_max`'s table, `fr_prep`/`fr_raw_block` in
`fractal.c`, `view_bad` in `settings.c`, and the random draw in `presets.c`.

**A new effect.** In `synth.c`, per slot in `slot_out` (RAM code: inline helpers only), as one more `FX_*` the FX
CHAIN can place, added at the end of the enum (presets store it by number): `FX_NAME`, `FX_ON_ID`, `FX_MIX_ID`,
`FXPG` (its page), `FX_ORD` (K2's order in `input.c`), the draw switch in `draw.c`, `pre_fx_on`'s order, the editor's
section list in `host/sim.c` `wd_engine`, and `slot_apply`'s `fx_order`. It runs only when listed and ON, so it costs
nothing until used. Measure with the host's `*_check.py` style: record, then check levels
and spectra in Python.

**Regenerate PARAMS.md** (after `host/run.sh`, which makes `build/host/gen`):

```sh
cc -std=gnu99 -Ihost -Iapp -Iapp/dsp -Ibuild/host/gen -o build/param_table host/param_table.c \
   app/dsp/fractal.c app/dsp/music.c app/dsp/synth.c -lm
build/param_table > docs/PARAMS.md     # then put the heading back
```

## Testing

- `FM1_BASE=base host/run.sh` builds `build/host/sim` from the real `app.c` and `dsp/*.c` (`-Wall -Wextra -Werror`)
  and runs every `host/tests/*.txt`, then the Python checks. Exit 0 means everything passes.
- A test script is lines of commands: `frames N`, `key K down VEL`, `press NAME`, `long NAME`, `enc NAME D [slow|fast]`,
  `midi on N V CH`, `shot FILE`, `rec FILE` / `recstop`, `expect WHAT VALUE`, `atleast`/`atmost`, `reboot`, `intro`,
  `jack in|out`. The full list is at the top of `host/sim.c`; `app_expect()` in `host.c` lists what `expect` can read
  (`pN` is registry value N of the edited slot).
- Encoders accelerate: a slow detent right after fast turns may still count as fast. Put `frames 10` between them.
- The harness keeps preset 17 of slots 1–3 as INIT and drum preset 1 as the first kit, so tests have known sounds
  (on the FM-1 every preset is drawn at random).
- Keep `audio_check.py` passing: pitch within 10 cents, off-harmonic energy below −30 dB.
- After changing a screen, look at the screenshots in `build/host/` and copy the README's and the manual's into `docs/img/`.
- **The web editor's tables are made from the firmware's**: after changing the registry, a page, a value's format,
  a function or the preset layout, run `build/host/sim host/web_data.txt web/editor` and commit
  `web/editor/fractal_data.js`, then `python3 host/bundle_editor.py` and commit `web/fractalscope-editor.html` (after any
  change in `web/editor/` too); `run.sh` fails while either is out of date. `host/sysex_check.js` (node) checks the
  editor's codec against 34_sysex's dumps. SysEx commands live in `app_sysex` (`sysex.c`); the editor's copy of the
  protocol in `web/editor/fractal.js`: change both. The app's SysEx statics are `frx_*`, since the unity build puts
  fm1-base's USB code (`sx_*`) beside them.
- **The stem renderer** (`build/host/stem OUT.f32 SCRIPT`, `host/stem.c`) plays the real app from a script of timed
  notes and writes raw float32 stereo at 44.1 kHz, for offline soundtrack tools
  (FractalSoundtrack, a skill that scores videos with FractalScope's sounds, vendors it). Its commands are listed at its top
  (`slot`, `preset`, `sound NAME`, `param`, `cc`, `in_tune`, `midi_on`/`midi_off`, `wait_samples`,
  `rec_start`/`rec_stop`). `in_tune` holds a loaded sound at its notes' pitch, for a score that must agree with a
  video's other sounds: its matrix rows to a pitch (PITCH, an oscillator's PITCH or DETUNE, GLIDE) at depth 0, and
  GLIDE 0. Unlike the harness it has the FM-1's factory set (`APP_STEM`: no INIT preset 17). `run.sh` builds it,
  renders `host/stem_test.txt`, and checks `in_tune` with `host/stem_tune_test.txt` (WHALE SONG held at 440 Hz).
- **The host's timing means nothing for the FM-1.** Measure CPU on the device with GLO3's meter (AUDIO LOAD, PEAK,
  XRUNS, SHED).

## Notes for AI coding assistants

- Read `CLAUDE.md` and `docs/PLAN-V2.md` before changing anything. Keep the plan's checklist (section 13), build log
  and appendices up to date when you finish a piece of work, and record the device build's memory numbers.
- You cannot run code on the FM-1. **Never say a change works on the hardware until its owner has tried it.** Give
  them a short list of what to try and wait for their report.
- The device build needs the JieLi toolchain; if you can't reach it, run the host tests and a syntax check, and say
  that the device build was not run.
- Every source file starts with `/* SPDX-License-Identifier: MPL-2.0 */`. C is gnu99. Comments say what a value means
  and its units. Keep both the host (`-Werror`) and device (`-Os -Wall`) builds free of warnings.
- Commit messages: a short summary line, then what changed and why. Don't commit `base/`, `build/`, `app/build/`,
  `app/web/` (generated words) or `.DS_Store` files. (`firmware.json` at the root is kept: the build rewrites it from
  `app/fm1.toml`, and firmware hubs read it.)

## Releasing a build

1. Set `APP_VERSION_STR` in `app/app.h`, and for a fork your own `id_prefix` and `repo` in `app/fm1.toml`.
2. Run the host tests and `./build.sh`; every check must say `ok`.
3. Refresh `docs/img/` (including `screen.png`, the hub card's picture in `fmhub.json`), the README and `docs/MANUAL.md`.
4. `./build.sh --release X.Y` and attach `app/build/fractalscope-X.Y.fwsc` and `firmware.json` to a GitHub release
   tagged `vX.Y`; `./build.sh --release X.Y --rfm1` makes `app/build/fractalscope-X.Y.rfm1` for the simulator and the
   other `.rfm1` hosts: attach it too, and copy it to `docs/fractalscope.rfm1`, which the README's "Try FractalScope in
   your browser" link opens in the simulator from `main` (raw.githubusercontent.com allows the cross-site download;
   release links don't). The Firmware Hub picks it up within three hours.

## Licence

FractalScope is MPL-2.0. fm1-base and felucca-bsp are MPL-2.0 too; parts of fm1-base's Bluetooth code from JieLi's SDK
are Apache-2.0. M-VAVE and FM-1 are trademarks of their owners; this project is not affiliated with M-VAVE.
