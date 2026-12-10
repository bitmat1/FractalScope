# FractalScope (first called FRACTAL) for the M-VAVE FM-1: research and plan

> This is v1's research and design (built, and running on an FM-1). The next version is planned in
> [docs/PLAN-V2.md](docs/PLAN-V2.md); `CLAUDE.md` is the guide for working on the code.

A replacement firmware for the M-VAVE FM-1 that makes sound from fractal mathematics. The screen shows a window onto a
fractal function. You zoom, pan and shift the window with the four knobs, and the window's contents *are* the
oscillator's single-cycle waveform, played at the pitch of each held note. The LFO, the arpeggiator and the step
sequencer each get their own fractal window. A global scale setting keeps everything they generate in key.

## 1. Research: what the FM-1 is, and what open firmware exists

### Hardware (from the BSP sources and docs)

| Part | What | Source |
| --- | --- | --- |
| SoC | JieLi AC79 family (BR28/"wl82"), **pi32v2** core at 360 MHz, 2 cores, FPU, no external RAM | felucca-bsp `chip/`, fm1_open README |
| RAM | 96 KiB `.data/.bss` + a ~336 KiB "pool" region for large buffers + 32 KiB RAM-code window | fm1-base `device/app.ld` |
| Flash | XIP code from 0x02000120; app slot ~568 KiB; a key/value store in 4 KiB A/B sectors | `app.ld`, `plat.h` |
| Display | 1.54" 240×240 TFT, RGB565 over SPI with DMA | `boards/fm1/fm1_lcd_hw.h`, `device/lcd.c` |
| Controls | 27 keys (F3–G5), 14 buttons (FX SEL ENV LFO EDIT GLO HOME SAVE ARP SEQ PLAY REC OCT- OCT+), **7 encoders**: SELECT, ALGO, PRESET and the four parameter knobs **K1–K4**, MASTER pot | `plat.h` enums |
| Audio | 44.1 kHz stereo codec, 24-bit samples into a double-buffered DMA block (256 frames ≈ 5.8 ms) | `boards/fm1/fm1_audio.h`, `app.h` |
| MIDI | USB-MIDI in/out, TRS MIDI in, BLE MIDI (optional) | `plat.h` |

The FM-1 manual's bottom bar labels "what each knob does". Those are K1–K4, the "four encoders" in this design.

### Open firmware projects studied

| Project | Licence | What it gave this design |
| --- | --- | --- |
| [m-vave/fm1_open](https://github.com/m-vave/fm1_open) (official, V14) | GPLv3 + linking exception; the engine is a **binary SDK** | Confirms the JieLi pi32v2 target and the update protocol. Needs a Windows-only toolchain, and its DSP is a closed `libfm1_engine.a`. Not chosen as a base. |
| [hugelton/Felucca](https://github.com/hugelton/Felucca) | GPL-3.0-only | The first full custom firmware: multi-engine synth, sequencer, scales. It proved bare-metal custom firmware works. Now unmaintained (succeeded by Fune). |
| [hugelton/felucca-bsp](https://github.com/hugelton/felucca-bsp) | MPL-2.0 | The open hardware layer split out of Felucca: clock, IRQs, flash, USB, LCD, keys, encoders, audio, the update loader. Fully open; builds on Linux. |
| [charlesvestal/fm1-base](https://github.com/charlesvestal/fm1-base) | MPL-2.0 | **The chosen base.** A platform layer on felucca-bsp with a small app contract (`app.h`/`app.c`), drawing and fonts, a key-value store, MIDI, a host simulator, a browser emulator and `tools/build.py`, which builds, packs (`.fwsc`) and installs. Apps on it may use any licence. |
| [charlesvestal/fm1-ctl](https://github.com/charlesvestal/fm1-ctl) | MPL-2.0 | A shipped firmware on fm1-base with scales, chords and an arpeggiator. Conventions for scale tables and the UI. |

### The app contract (fm1-base `app.h`)

```c
void app_init(void);              // boot: engine + saved settings
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);  // audio IRQ: n stereo frames, 24-bit
void app_panic(void);             // silence (before a flash write / update)
void app_ui_init(void);           // first screen
void app_frame(void);             // UI: input + redraw, ~60 Hz, main loop
void app_input_only(void);        // between frames
void app_say(const char*, const char*);  // a short message (and to the screen reader)
```

Platform calls the app uses: `plat_enc(EN_K1..)`, `plat_buttons()`, `plat_keys()`, `plat_midi_in/send`,
`plat_store_load/save`, `plat_leds`, `plat_ms`, and the canvas: `cv_begin / cv_rect / cv_line / cv_pset / cv_text /
cv_blit` (strip renderer, RGB565, DMA blit).

### Constraints that shape the design

1. **CPU erratum** (felucca-bsp `docs/CPU.md`): inlined 32×32→64-bit multiplies next to 16-bit loads now and then
   corrupt a register. **All DSP here is float or 32-bit integer.** No `int64` math and no `int16` tables are read in
   hot loops. The delay line is float.
2. **No libm**: the firmware is freestanding. All math (sin, exp2, tan, log2) is in `dsp/fmath.h`.
3. **RAM**: wavetables are float, double-buffered (2 × 8 KiB). The canvas (240×176 RGB565 = 84 KiB) and the delay line
   sit in the pool section.
4. **Audio IRQ budget**: 5.8 ms per block at 360 MHz. Fractal evaluation is far too heavy for the IRQ, so it runs in
   the main loop, sliced across frames. The IRQ only reads finished tables.
5. **Toolchain**: JieLi's Linux clang 4.0.1 for pi32v2 (`tools/get_toolchain.sh` in fm1-base) and three files from
   the AC79 SDK, for packaging.

## 2. Architecture

```
            main loop (app_frame, ~60 Hz)                     audio IRQ (app_render, 44.1 kHz blocks)
 ┌─────────────────────────────────────────────┐   ┌───────────────────────────────────────────────┐
 │ input: keys, buttons, K1-K4, SELECT/ALGO/    │   │ MIDI in → event handling                       │
 │        PRESET  ──► params / note events ─────┼──►│ event ring (SPSC) → note on/off                │
 │                                              │   │ clock: tempo, swing → ARP + SEQ step triggers  │
 │ fractal jobs (sliced):                       │   │ LFO: fractal table lookup → pitch/cut/amp/warp │
 │   OSC view → 1024-pt table → mip-map (7 lv) ─┼──►│ 8 voices: mip-mapped wavetable osc, ADSR,      │
 │   LFO view → 256-pt table ───────────────────┼──►│   TPT state-variable low-pass per voice        │
 │   ARP view → step values ────────────────────┼──►│ sum → drive (soft clip) → delay → MASTER       │
 │   SEQ view → step degrees + gates ───────────┼──►│                                               │
 │ screen: header / fractal view / knob footer  │   │ notes out over USB-MIDI                        │
 └─────────────────────────────────────────────┘   └───────────────────────────────────────────────┘
```

Tables are published by swapping a pointer (one atomic 32-bit store). Parameters are 32-bit floats or ints written by
the main loop and read by the IRQ, so no locks are needed.

### Source layout

| File | What |
| --- | --- |
| `app/dsp/fmath.h` | Freestanding math: sin (table and polynomial), exp2, log2, tan, tanh |
| `app/dsp/fractal.[ch]` | The fractal library and the *view* (window) model; table generation, sliced |
| `app/dsp/music.[ch]` | Scales, quantising, the ARP and SEQ note logic from fractal step values |
| `app/dsp/synth.[ch]` | Voices, envelopes, filter, LFO, clock, delay, event ring; `synth_render()` |
| `app/app.c` / `app.h` | fm1-base glue: UI pages, drawing, input, settings, store |
| `app/fm1.toml`, `app/words.tsv` | Build settings and the screen reader's words |
| `host/` | A self-contained host harness: platform stubs, a framebuffer and font, WAV + PNG output, scripted tests |

## 3. The fractal mathematics

Every fractal page holds a **view**: `{func, zoom, x, y, morph, detail, edge}`. The window is one waveform period wide.

* **x** is a 32-bit fixed-point position in the function's period, so 1-D functions scroll forever and stay exact.
  For integer bases, `x·bⁿ mod 2³²` is a plain 32-bit multiply (no 64-bit math, and exact at any zoom).
* **zoom** is in quarter-octaves. The window's width is `2^(-zoom/4)` periods.
* **Self-affine zoom**: for a 1-D function with Hölder exponent *H*, the window's height scales as `width^H`. Zooming
  in then shows the same roughness at every depth, which is the fractal's defining property, made playable.
* **y** moves the window up or down, measured in window heights from the curve's value at the window's centre (so the
  curve never gets lost while zooming). Values that leave the window are treated by the **edge** mode: FOLD
  (triangle wavefolding), CLIP or WRAP. Moving up and down is therefore audible: it folds the waveform.
* For 2-D fractals the window is a horizontal **scanline** through the complex plane: x is the real axis, and **y moves
  the scanline up and down** (the imaginary coordinate). The waveform is the smooth escape-time along that line. A
  minimap shows the set, the scanline and the window.
* **detail** adds octaves (1-D) or iterations (2-D). Octaves also grow with zoom, so detail never runs out.
* **morph** is each function's own shape parameter.

| # | Function | Formula | morph |
| --- | --- | --- | --- |
| 0 | WEIERSTRASS | Σ aⁿ cos(2π 3ⁿ x) | roughness *a* (0.35–0.85), H = −log a / log 3 |
| 1 | TAKAGI (blancmange) | Σ wⁿ s(2ⁿ x), s = distance to the nearest integer | weight *w* (0.4–0.9) |
| 2 | CANTOR (devil's staircase) | generalised Cantor function, mirrored to make a loop | middle-gap ratio |
| 3 | RIEMANN | Σ sin(2π n² x) / nᵖ | exponent *p* (1.5–3) |
| 4 | FBM | Σ gᵒ · smooth-noise(2ᵒ x), periodic hash lattice | persistence *g* |
| 5 | MANDEL | z ← zᵈ + c along the scanline | power *d* = 2…5 (multibrot) |
| 6 | JULIA | z ← z² + c, c = 0.7885·e^{iθ} | angle θ |
| 7 | SHIP (burning ship) | z ← (\|Re z\| + i\|Im z\|)² + c | contrast |

### Oscillator tables

1. The OSC view is evaluated at 1024 points (sliced: ~256 a frame) into a back buffer, folded by the edge mode.
2. The mean (DC) is stored separately and taken off at playback, so moving the window up and down changes the timbre
   but adds no offset.
3. A **mip-map** is built by repeated half-band decimation (7-tap `[-1 0 9 16 9 0 -1]/32`): 1024, 512 … 16 samples.
4. The buffers are swapped. Each voice picks the level for its pitch (`log2(f·1024/fs)`) and cross-fades between two
   levels, so high notes don't alias.

## 4. LFO, arpeggiator and sequencer: fractal everywhere

* **LFO**: its view is rendered into a 256-point table and read at RATE (free Hz, or a tempo division). DEST: PITCH,
  FILTER, AMP or WARP (phase-distortion of the oscillator's read position: a CZ-style timbre sweep). A dot rides the
  curve on screen.
* **ARP**: the ARP view is sampled at STEPS points (the step centres). Held notes, sorted and spread over OCTAVES, form
  a pool. At each step the curve's value (−1…1) picks the note from that pool. The curve's shape is the arp pattern:
  zoom or pan it and the pattern changes. Modes: OFF, ON, LATCH. The screen shows the curve, the step staircase and the
  playing step.
* **SEQ**: the SEQ view is sampled at STEPS points. Each value is quantised to a **scale degree** over RANGE octaves
  around the root, so the generated melody is always in key. **Gates** come from the curve's roughness: the steps with
  the steepest local slope (the top DENSITY %) play, and the rest are rests. The keys transpose the sequence by scale
  degrees, so it stays in key. PLAY starts and stops it.
* **Scales** (GLO page): CHROMATIC, MAJOR, MINOR, DORIAN, PHRYGIAN, LYDIAN, MIXOLYDIAN, LOCRIAN, HARM MINOR,
  MEL MINOR, MAJ PENT, MIN PENT, BLUES, WHOLE TONE, HIRAJOSHI and IN SEN, with a ROOT of C to B. Optional
  **KEY LOCK** snaps the keyboard to the scale too.

## 5. Controls

| Control | Use |
| --- | --- |
| HOME | OSC fractal page |
| LFO / ARP / SEQ | that section's fractal page; press again (or EDIT) for its settings page |
| ENV | amp envelope (A D S R) |
| FX | filter (cutoff, resonance, env amount), drive, delay |
| GLO | scale, root, tempo, key lock, swing, theme |
| **K1 / K2 / K3 / K4** on any fractal page | **ZOOM / X (left-right) / Y (up-down) / FUNCTION** |
| SELECT / ALGO / PRESET on any fractal page | MORPH / DETAIL / EDGE |
| SEL (held) | fine steps for K1–K3 and the top encoders |
| PLAY | start or stop the sequencer |
| REC | arp on or off (quick toggle) |
| OCT- / OCT+ | keyboard octave |
| SAVE | store all settings to flash |

## 6. Build, test and install

* **Host harness** (`host/run.sh`): compiles the real `app.c` and DSP against stubs with the system `cc`. It runs
  scripted tests (keys, knobs, pages), writes WAV renders and PNG screenshots, and checks for NaNs, clipping and
  silence.
* **Device**: place `app/` beside a clone of fm1-base (`git clone --recursive`), install JieLi's Linux toolchain
  (`tools/get_toolchain.sh`) and the AC79 SDK files, then run `tools/build.py ../fractal-fm1/app`. This gives
  `app/build/fractal.fwsc`. Install it with fm1-base's web installer or `tools/fm1_install.py`. Back up first: stock V15
  can be restored through the installer.

## 7. Risks and mitigations

| Risk | Mitigation |
| --- | --- |
| Not yet run on hardware | Host harness covers logic, audio and screens. fm1-base's update entry stays in the image, so a bad build can be replaced over USB, and two failed boots drop to UBOOT. |
| IRQ overrun with 8 voices | Control-rate (32-sample) modulation; voices shed on `app_overload` (APP_OVERLOAD hook); MAX VOICES on GLO |
| Float precision at deep zoom (2-D sets) | 2-D zoom capped at 14 octaves; 1-D uses exact 32-bit phase arithmetic down to 24 octaves |
| Aliasing from rough waveforms | Mip-mapped tables with level cross-fading |
| CPU erratum | No 64-bit multiplies; no 16-bit table loads in hot loops |
