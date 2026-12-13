# FractalScope: a guide for AI assistants and new contributors

FractalScope is replacement firmware for the **M-VAVE FM-1** synthesizer. Its sound comes from fractal mathematics: a window
onto a fractal function is the oscillator's waveform. It is an app for
[fm1-base](https://github.com/charlesvestal/fm1-base) (which runs on
[felucca-bsp](https://github.com/hugelton/felucca-bsp)).

## Current state

- **v1 is done**. It builds and **runs on the owner's FM-1**, installed with M-Flasher. `README.md` is a short overview and `docs/MANUAL.md` the full manual (v1's README is in git history, before commit 67b7076).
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
  report. P7e's host side (19_together, level_check) is done; its CPU and by-ear parts wait for the owner's FM-1. P8
  (README for v2, words, screenshots, fm1.toml) is done, except the `15_smooth` test. The owner's fifth request
  (Appendix F, P7f: string and attractor as layers) was replaced by the **sixth (Appendix G, P7g)**: slots 1–3 run
  one engine, FRACTAL, whose voices have **four identical oscillators**; each oscillator's FUNCTION is a fractal, a
  basic shape, **ETCHSKETCH** (a hand-drawn wave), **STRING** or **CHAOS** (one Rössler attractor). OSC2–4 have a MODE
  (MIX, RING, PM, FEED) acting on the oscillator before. DRUMS (slot 4) has KIT, MIX, SHAPE and COLOR. On the owner's
  FM-1 G peaked at 88 % with SHED 14 for 8 notes in slot 1, so the **seventh request (Appendix H, P7h)** made the
  render lighter (the owner: all four slots and the drums at 78 %, no XRUNS or SHED) (envelopes per chunk, `tab_chunk`, silent slots
  skipped, five render functions in RAM with `PLAT_RAM_CODE`), added **FX4 DIST** and **FX5 COMP** (they reuse
  Appendix F's attractor IDs: `PRE_VERSION 6`), a **SPEAKER** setting (STEREO, MONO, MONO INV), and moved the
  pages: **SEL** has EDIT1–EDIT8, **EDIT** has MIX1, MIX2 and the MATRIX, GLO2 SLOTS (the four levels), GLO3
  (COLOUR, SPEAKER, CPU). PAN only got louder on the owner's FM-1; the **eighth request (Appendix I, P7i)** added a
  test page and a long HOME (LATCH on while keys are held, else LATCH off and every note off). The owner then found
  the cause: the minijack pushed fully in makes everything mono; pulled out a little it is stereo. The **ninth request
  (Appendix J, P7j)**, waiting for the owner's report, removed the test page and ARP KEYS, and added a **fractal zoom
  intro** ("FRACTAL SCOPE"), an **oscilloscope HOME**, a **CHAOS LFO** (Lorenz), **GLO4 MIDI** (a channel per slot,
  drums on 10, reusing IDs 309–311 and 229 with `SET_GEN 1`), **kept ETCHSKETCH drawings** (in the settings) with
  RANDOM and RESET, and a **long GLO** for SCALE + KEY LOCK; 34 pages. The owner confirmed the scope, CHAOS, kept
  sketches and the long presses (CPU 76 %; MIDI not tried). The **tenth request (Appendix K, P7k)**, waiting for the
  owner's report: the intro computed whole before it is sent (no tearing), no platform splash (`APP_SPLASH`), and
  flown by hand after a knob turn (K1 zoom, K2/K3 pan, K4 Julia); SEL's pages are **OSC1 FUNCTION** (FUNCTION, ZOOM,
  X, Y) and **OSC1 SETTINGS** (MORPH, MORPH2, EDGE, DETAIL) … OSC4; **HOME1 MAIN, HOME2 LEVELS, HOME3 TUNING** all
  with the scope (EDIT is the MATRIX alone); **one SCALE and ROOT for slots 1–3** (IDs 32 and 141 reused, `SET_GEN
  2`); GLO3 **SLOT, COLOUR1, COLOUR2, SPEAKER** (2 of 32 colours a slot); DRUMS: **black keys play and pick drums,
  white keys toggle the picked drum's steps**, SEQ SEQUENCE (STEPS, RATE, DENSITY, SWING) and SEQ DRUM (DRUM,
  FUNCTION: RECORD, EUCLID or a fractal, ZOOM/HITS, X/ROTATE; X at IDs 133–140, `PRE_VERSION 7`). The **eleventh
  (Appendix L, P7l)**: every slot's sequence and ARP step on **one shared clock** (`clk_whole`/`clk_frac` in
  synth.c; a slot started while another runs joins at the step it would have reached), and a **long PLAY** restarts
  the playing sequences, the edited slot's and every running ARP from step 1 together (`EV_SEQ_ALL`). **PLAY** starts the edited slot's sequence (no long SEQ);
  voices are fixed at 8; **every preset is drawn at random** (`FAC_GEN 2`: the first start replaces saved ones too;
  the harness keeps preset 17 INIT and drum preset 1 the first kit). Presets were FRB3 (912 B; FRB4 since Appendix N); Appendix F's FRB2
  banks convert on load. **Appendix M** (after comparing FractalScope with the other FM-1 firmwares): **P7m** is built and waits for
  the owner's report: a GLO5 SYNC page (35 pages) with MIDI clock SEND (`app_tick_fast` + `plat_midi_rt`) and FOLLOW
  (stamped ticks, `midi_stamp`), CC in and out (a fixed map, 20–23 the knobs, 102–117 the windows, sustain, mod wheel
  as the matrix's WHEEL), Program Change and tap tempo (SEQ on GLO1/GLO5), reusing OLD IDs 226–228 with `SET_GEN 3`,
  and a **screensaver** (OCT- + OCT+, or 10 minutes of quiet: a sparse tune and a Julia set; any key ends it).
  **P7m2** (built, waiting for the owner's report): **FX6 REVERB** (one shared Freeverb-style reverb, each slot's SEND,
  global SIZE and TONE; IDs 230–232, `PRE_VERSION 8`, `SET_GEN 4`; its lines are 16-bit floats, since int16 lines
  hummed or died early; 36 pages then; no OLD ID is left) and the **owner's twelfth request** (Appendix M.7): the
  screensaver draws strange sounds (the slots' own kept and put back), starts muted, PLAY turns the sound on and off,
  any other key ends it and every sequence stays stopped (the owner: "working perfectly"). The **thirteenth request
  (Appendix N, P7n)**, waiting for the owner's report: the LFOs' RATE 0.001–100 Hz (0..200, `PRE_VERSION 9`, older
  presets moved to the new scale), and the drums' white keys showing steps 17–32 with the top F# (C#/D#: 1–16).
  Then **option A of N.3 (P7n2, Appendix N.4)**, waiting for the owner's report: **LFO3 and LFO4** (basic shapes:
  SINE .. S&H, CHAOS; no window), **ENV3** (in v1's retired IDs 6, 12, 13, 16) and **ENV4**, and **16 matrix rows**
  (MATRIX shows 8 and scrolls). Presets are **FRB4** (956 B, `PRE_VERSION 10`, rows packed in 3 bytes: `pre_row_get`/
  `pre_row_put`); FRB3 banks convert on load (`pre_from_frb3`); the settings keep `SET_NG` (312) values. 40 pages (38 since N.6).
  Then **Appendix N.5 (P7n3)**, waiting for the owner's report: the MATRIX's SOURCE in the owner's order, LFOs and
  envelopes always on (no long ENV or LFO), **ENV + GLO then PLAY** randomizing every preset with its name kept
  (`randomize_all`), and basic shapes zoomed out to 8 cycles in the LFO, ARP and SEQ windows (`fr_zoom_min`).
  The owner then saw the CPU meter past 100 %: **Appendix N.6 (P7n4)**, waiting for the owner's meter, made the
  render lighter (a table fade reads one mip level of each table, a level under 1/8 is skipped, silent slots skip
  their effects' values) and **removed LFO4 and ENV4** (`SYN_LX`/`SYN_EX` 1, their IDs OLD; 38 pages).
  **Appendix N.7 (P7n5)**, waiting for the owner's report: LFO1-3 run only while a row reads them; every drawn
  FRACTAL sound has row 1 VEL -> AMP +50 %; the factory presets grow stranger with their number (`pre_randomize`'s
  weird, `pre_wild_rows`); the screensaver's sounds get 9-14 deep random rows and very slow LFOs and envelopes.
  (The owner: CPU peak 73 % with all slots running.) **Appendix O (P7o)**, waiting for the owner's report: SAVE
  goes back to HOME; the LFO pages' knobs are K1 FUNCTION, K2 ZOOM, K3 X, K4 Y; **LFO3 is a window like LFO1 and
  LFO2** (`V_LFO3`, `SYN_NLFO` 3, an LFO3 SETTINGS page: 39 pages; its window kept in val[] at the OLD IDs 312-316,
  321-325 by `w5_get`/`w5_put`; `PRE_VERSION 11`, `pre_v10` converts its SHAPE); GLO2 has a meter per slot
  (`syn_st.out_pk`, `vu_frame`) and no names. **Appendix P (P7p)**, waiting for the owner's report: presets as
  **SysEx** (the SAVE page's K1 past 32: SX SND, SX SLOT, SX ALL; dumps received into the working copy or the banks;
  live SET/VIEW/FUNC/ROW/NAME/STEPS; `app_sysex`, frames `F0 7D 46 52 ..`, statics `frx_*`), a **web editor and
  librarian** in `web/editor/` (every value at once; `fractal_data.js` written by the harness, checked by `run.sh`),
  and the SEQ page's knobs K1 FUNCTION, K2 ZOOM, K3 X, K4 Y. **Appendix Q (P7q)** (the owner: "That all seems to work now"): the bulk paced to
  fm1-base's 384-byte SysEx ring, GLO5 PROGRAM **128** (n: slot n / 32, preset n % 32 + 1; `PC_128`, the old ON) or
  SLOT, sent when PRESET picks; **GLO held + PLAY** all four sequences; SysEx TRANSPORT, NOTE, RANDOMIZE; the editor's
  keybed, transport and preset list. **Appendix R (P7r)**, waiting for the owner's report: slots 1-3's factory
  presets are **96 named sounds** (`app/factory.c`: recipes of KEY=VALUE changes from INIT read by `fac_named`; slot 1
  traditional, slot 2 classic synth, slot 3 weird with many rows), `FAC_GEN 3` (an update remakes every bank once),
  ENV + GLO then PLAY still draws random sounds; drawn ARP/SEQ STEPS are 4, 8, 16 or 32 only. **Appendix S (P7s)**,
  waiting for the owner's report: a long SEQ on DRUMS' SEQ pages draws a new drum sequence (steady KICK and SNARE),
  the LFOs' SYNC RATEs 32 BAR to 1/64 (`SYN_LDIV`, `PRE_VERSION 12`), **GLO6 SCOPE** (CHANNELS L+R or L/R,
  LISSAJOUS, TIME, GAIN; kept in the settings; the tap in stereo; 40 pages), and the header's key only with KEY LOCK. **Appendix T (P7t)** (the owner: "it works fine"): a **song** per slot (SEQ
  SONG, page 9 of 41: up to 32 entries of a preset or REST and 1-64 bars, kept at the end of the settings: `song`,
  `sg`, `song_frame`; the render's `seq_t0`/`seq_at`/`seq_gen`, `EV_SEQ_AT`), and the settings read and written
  through `fz_io` (2.6 KB of RAM back). **Appendix T.2 (P7t2)**, waiting for the owner's report: a **sequence library** per slot (SEQ COPY TO LIBRARY, page 10 of
  42: P01-P32 the presets' own sequences, S01-S16 16 more in store objects 34-35, `sq_rec_t`, `sq_read`/`sq_write`;
  Appendix T.3 (the owner: "Installed and working"): K1 SOURCE, K2 DEST, K3 UNTIL, K4 COPY (clockwise twice) copies a
  place's sequence into a range, P places included (`sl_copy`, `sq_to_pre`); SAVE stores into an S place; a long SEQ
  turns the song on; the page draws the slot's sequence like SEQ SETTINGS; SOURCE opens on OWN; SEQ SONG's header shows
  TOTAL - n BARS; the named factory presets draw their own sequences, `pre_random_seq`; `FAC_GEN 4`: the update remakes every bank once) and the song's **SEQ** column (K3: OWN, Pnn, Snn;
  `song_seq` in the settings) with **SAME** entries (the sound kept); a long SEQ on SEQ SONG turns the song on, a
  long SEL copies an entry. Backup format 3 (2 still restores). **Appendix U (P7u)** (the owner: "the battery gauge looks fine"): a **battery gauge** under the
  header's slot dots on every page (`APP_BATTERY_RAW`, `draw_battery`, `bat_fill`: 501-621 counts, red under 531). **Appendix V (P7v)**, waiting for the owner's report: DRUMS' SEQ DRUM page is K1 FUNCTION, K2
  ZOOM (a 1-D function's out to -48, 8 cycles; EUCLID: HITS), K3 X (EUCLID/RECORD: ROTATE), K4 Y (a fractal track's
  ROTATE value, -32..31: `drum_lim`, `drum_at`), the track by the black keys alone. The LFO tables are int16 and single-buffered and `fz_raw` shares RAM
  with `fz_v4` to fit. **Appendix W** (branch `debug/audio-load`) added the load meter (GLO3, SysEx PERF, the editor's
  Performance tab). **v3 (Appendix X, branch `v3`)**, waiting for the owner's report, is a **clean break**: nothing
  stored before loads (`PRE_MAGIC` "FRP3" version 1, banks "FRB5", settings "FRC3", backup format 4, `APP_VERSION_STR`
  3.0; every conversion is gone); **three oscillators** (`NOSC`/`SYN_OSC` 3; OSC4's IDs are now MOD1–MOD4 and LFO3's
  window); an **FX CHAIN** page (`P_FX1`..`P_FX4` at 312–315 pick DIST, COMP, CHORUS, DELAY or none in order; each
  runs only when listed and ON: `P_XON` 316, `P_KON` 321, `slot_out` in synth.c); **HOME4 MACROS** (MOD1–MOD4, matrix
  sources `MS_MOD1..4`, CC 114–117); **MUTE/SOLO** by a quick flick of a LEVEL knob (`lev_turn`; not stored);
  **SEQ ALL SONGS**; KEY LOCK lights the keys in the key and mutes the rest; `app.c` split into parts (Layout). Registry
  IDs were renamed in place, never renumbered. The owner: "everything works as expected and the audio load is
  reduced". **v3.1 (Appendix Y)** (the owner: "3.1 is all good"; merged into main): any effect in any of the FX CHAIN's four places
  (`FX_FILTER`, `FX_REVERB` added at the enum's end; FILTER per note, place 1 only), the pages **FX1–FX4** are the
  places' effects (`FXPG`, `page_fx`; an empty place passed over), a **REVERB per slot** in its chain (`rev_pass`;
  SIZE and TONE per preset, MIX `P_RVSEND`, ON `P_RVON` 322; 323–324 spare), `PRE_VERSION` 2 with `pre_upgrade`
  converting v3.0 presets, `APP_VERSION_STR` 3.1. 41 pages. Device build after v3.1: image 332,592 B, RAM 93,060 of
  98,304 (5.2 KB left), pool 315,716 of 344,064 (28 KB left), RAMTEXT 23,336 of 32,768. The README is a short overview, [`docs/MANUAL.md`](docs/MANUAL.md) the manual; [`docs/DEVELOPING.md`](docs/DEVELOPING.md)
  explains building and the architecture, [`docs/PARAMS.md`](docs/PARAMS.md) lists every registry ID. Read [`docs/PLAN-V2.md`](docs/PLAN-V2.md) before changing anything. It has:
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
| `app/presets.[ch]` | The stored preset (`preset_t`, by registry ID), banks, INIT, the random draw and its names (RANDOMIZE, ENV + GLO then PLAY). Included by `app.c`. |
| `app/factory.c` | (Appendix R) Slots 1-3's 96 named factory sounds, each a recipe of KEY=VALUE changes from INIT (the keys are listed at its top), read by `fac_named`. Included by `app.c`. |
| `app/app.c`, `app/app.h` | The app. A **unity build**: fm1-base's `device/unity.c` includes `app.h`, then the platform, then `app.c`, and `app.c` (v3) includes its parts in order, each seeing the ones before it: `slots.c` (slot_t, windows, MUTE/SOLO masks), `settings.c` (object 0), `banks.c` (banks, factory set; includes `factory.c`), `sequences.c` (stored sequences, drums' steps, matrix destinations, FX CHAIN, `slot_apply`), `jobs.c` (fractal jobs), `ui.c` (pages, controls, footer names and values), `input.c` (turns, page changes, SAVE, RANDOMIZE, PRESET), `song.c`, `library.c`, `midi.c`, `sysex.c` (SysEx, then the presses, `input()` and the lights), `draw.c`, `contract.c` (`app_init`, `app_render`), `intro.c`, `saver.c`, `frame.c` (`app_frame`, backup), `host.c` (PLAT_HOST only: `app_expect`). |
| `app/dsp/fractal.[ch]` | The 17 functions (8 fractals, 6 shapes, ETCHSKETCH, the STRING and CHAOS pictures) and the window model (`fr_view_t`, `fr_prep`, `fr_raw_block`, `fr_measure`, `fr_finish`) |
| `app/dsp/synth.[ch]` | Voices with four oscillators (int16 tables, int16 string lines, the Rössler attractor; MIX/RING/PM/FEED) and the drums, mip-mapped tables (crossfaded on a swap), three ADSRs, SVF filter types, three LFOs, clock, ARP/SEQ playback, the matrix's per-voice and per-slot destinations, DIST, COMP, chorus, int16 delay, the SPEAKER mode. Runs in the audio interrupt; its inner loops are `PLAT_RAM_CODE` (called through `PLAT_FAR`; every helper they use always inline, or the link fails). |
| `app/dsp/music.[ch]` | Scales, quantising, ARP note choice, SEQ generation |
| `app/dsp/fmath.h` | Freestanding float maths (the device has no libm): sin, exp2, log2, pow, tan, soft clip, hash |
| `app/fm1.toml` | fm1-base build settings (`o2 = ["dsp/*.c"]`: the DSP compiles at -O2 outside the unity build) |
| `app/words.tsv` | Screen-reader words |
| `host/` | **Our own host harness**: `sim.c` stubs the platform and draws the screen. It runs `host/tests/*.txt` scripts and writes PNG screenshots and WAV recordings. `audio_check.py` measures pitch and aliasing; `fx_check.py` the filter types, chorus, delay and matrix (9_fx, 10_matrix); `string_check.py`, `chaos_check.py` and `drum_check.py` the STRING and CHAOS functions and the drums (16_string, 17_chaos, 18_drums); 20_sketch ETCHSKETCH; 43_v3 the FX CHAIN (v3.1: the place pages, the v3.0 conversion), MUTE/SOLO, MACROS, ALL SONGS and KEY LOCK's keys; `extras_check.py` DIST, COMP, the SPEAKER modes and a delay's tail (21_extras); 22_midi GLO4 MIDI, long GLO and kept sketches; 23_intro the intro; `param_table.c` makes `docs/PARAMS.md`. |
| `host/stem.c` | The stem renderer: the real app from a script of timed notes, raw float32 out (`build/host/stem OUT.f32 SCRIPT`), for offline soundtrack tools (FractalSoundtrack vendors it). Includes `sim.c` with `APP_STEM` (the FM-1's factory set, not the harness's INIT preset 17). |
| `web/editor/` | The web editor and librarian (Appendix P): `fractal.js` the protocol and preset codec, `editor.js` the page, `web/fractalscope-editor.html` the one-page bundle from `python3 host/bundle_editor.py`; `fractal_data.js` generated by `build/host/sim host/web_data.txt web/editor` (`run.sh` fails if stale); `host/sysex_check.js` checks the codec against 34_sysex |
| `docs/img/` | Screenshots for the README and `docs/MANUAL.md` (copied from `build/host/`) |
| `base/` | (gitignored) an fm1-base checkout: `git clone --recursive https://github.com/charlesvestal/fm1-base base` |

## Build and test

```sh
# host harness (any Linux/macOS with a C compiler, Python 3 + Pillow, numpy for the audio checks)
git clone --recursive https://github.com/charlesvestal/fm1-base base     # once
FM1_BASE=base host/run.sh            # builds build/host/sim from the real app code, runs every test, exit 0 = pass

# device firmware: app/build/fractalscope.fwsc
base/tools/setup_toolchain.sh        # once: JieLi toolchain + AC79 SDK files into base/.toolchain, and base/.venv
./build.sh                           # Linux x86-64 natively; macOS through Docker/podman (must be running)
```

- `./build.sh --rfm1` builds `app/build/rfm1/fractalscope-dev+COMMIT.rfm1` (fm1-base's host build in WebAssembly) for
  the FM-1 Browser Simulator, RemoteFM1 and FM1VST; it needs Emscripten (`source ~/emsdk/emsdk_env.sh`).
  `--release X.Y --rfm1` names it `fractalscope-X.Y.rfm1`.
- `build.sh` uses `base/.venv/bin/python`, which has Pillow. `PYTHON=...` overrides it.
- The build prints the image, RAM and pool sizes, and runs checks: no 64-bit multiply inlined beside a load, no
  soft-double routines, register access only through felucca-bsp. **All checks must say `ok`.**
- The owner installs `app/build/fractalscope.fwsc` with **M-Flasher** (or `base/tools/fm1_install.py`, which needs `mido`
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
     0xA4000..0xBBFFF, 30..33 at 0x9C000..0xA3FFF), 34..35 the sequence library (`OBJ_SEQ0`, at 0x98000 and 0x9A000; 0xDE000 is the
     last free pair)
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
- After a change to a screen, regenerate the screenshots and look at them, then copy the README's and the manual's into `docs/img/`.
- Commit messages: a short summary line, then what and why.
