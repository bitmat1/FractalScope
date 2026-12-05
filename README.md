# FRACTAL: a fractal synthesizer firmware for the M-VAVE FM-1

> **v2 is being built.** This manual describes v1. From v2 phase 1 the controls work differently: SELECT steps
> through 21 pages, K1–K4 always edit the four values at the bottom of the screen, the oscillator's window is edited on
> the EDIT pages, and holding a button turns its function on or off (ARP, SEQ, FX, LFO, GLO's scale, ...). The new
> controls are described in [docs/PLAN-V2.md](docs/PLAN-V2.md), sections 3 and 4; from phase 3 the effects, ENV2,
> LFO2, the finer window controls and the modulation matrix are there too (sections 6 and 7). This manual is
> rewritten when v2 is finished.

FRACTAL replaces the FM-1's firmware with a synthesizer whose sound is made from fractal mathematics. The screen shows
a window onto a fractal function. **That window is the oscillator's waveform**, repeated at the pitch of every key you
hold. Turn the four knobs to zoom in or out, move left or right, and move up or down. The fourth knob switches
between eight fractal functions. The LFO, the arpeggiator and the step sequencer each have their own fractal window,
and a scale setting keeps everything they generate in key.

| | | | |
| --- | --- | --- | --- |
| ![](docs/img/osc_weierstrass.png) | ![](docs/img/osc_takagi.png) | ![](docs/img/osc_cantor.png) | ![](docs/img/osc_riemann.png) |
| ![](docs/img/osc_fbm.png) | ![](docs/img/osc_mandelbrot.png) | ![](docs/img/osc_julia.png) | ![](docs/img/osc_ship.png) |
| ![](docs/img/lfo_window.png) | ![](docs/img/arp_window.png) | ![](docs/img/seq_window.png) | ![](docs/img/glo_lydian_d.png) |

*(Screenshots from the host harness, which runs the real app code against a simulated FM-1.)*

> **Status:** v1 builds with fm1-base and runs on an FM-1 (installed with M-Flasher). It is also tested on the host:
> logic, screens, pitch accuracy, aliasing and persistence. **v2 is planned** (64 presets, 4 slots at once, a
> modulation matrix, more effects, a new page layout): see [docs/PLAN-V2.md](docs/PLAN-V2.md). This manual describes v1.

## How it works

The plan and the research behind it (hardware, open firmware projects, constraints) are in [PLAN.md](PLAN.md).

### The fractal window

Every fractal page holds a window `{function, zoom, x, y, morph, detail, edge}`.

* **1-D functions** (Weierstrass, Takagi, Cantor, Riemann, FBM) are periodic, and x is a 32-bit fixed-point position,
  so you can scroll forever. The integer-base sums (3ⁿ x, 2ⁿ x, n² x) are exact 32-bit multiplies, so zooming 24
  octaves deep (×16 million) still gives real detail. The window's height follows its contents (the RMS about the
  window's mean). For a self-affine fractal that equals width^H, so every zoom level looks equally rough. **Y** moves
  the window up or down. Whatever leaves the window **folds** back in (or clips, or wraps), so moving up and down is
  wavefolding you can see. The dim "ghost" trace shows the curve before folding.
* **2-D fractals** (Mandelbrot, Julia, Burning Ship) are sampled along a horizontal **scanline** of the complex plane.
  X pans along the real axis and **Y moves the scanline up and down**. The waveform is the smooth escape time. A
  minimap shows the set, the scanline and your window on it.
* The 1024-point oscillator table is evaluated a slice per frame in the main loop, never in the audio interrupt. It
  is DC-corrected and mip-mapped into 8 levels plus a pure-fundamental top level, then published by swapping a
  pointer. Each voice picks and cross-fades levels by pitch. Off-harmonic (aliased) energy measures below −37 dB
  across the keyboard and −55 dB at the very top, on the roughest windows.

| K4 | Function | Formula | MORPH controls |
| --- | --- | --- | --- |
| WEIER | Weierstrass | Σ aⁿ cos(2π·3ⁿx) | roughness *a* |
| TAKAGI | Takagi / blancmange | Σ wⁿ·dist(2ⁿx, ℤ) | weight *w* |
| CANTOR | Cantor's devil's staircase | generalised, mirrored into a loop | the middle gap |
| RIEMANN | Riemann's function | Σ sin(2π n²x) / nᵖ | exponent *p* |
| FBM | fractal Brownian noise | Σ gᵒ · noise(2ᵒx), deterministic | persistence *g* |
| MANDEL | Mandelbrot (multibrot) | z ← zᵈ + c | power *d* = 2…5 |
| JULIA | Julia set | z ← z² + 0.7885·e^{iθ} | angle θ |
| SHIP | Burning Ship | z ← (\|Re z\| + i\|Im z\|)² + c | contrast |

### LFO, arpeggiator and sequencer

* **LFO**: the LFO window is read as a 256-point cycle at RATE (Hz, or synced to the tempo). It modulates PITCH,
  FILTER, AMP or WARP (a phase-distortion sweep of the oscillator). A dot rides the curve on screen.
* **ARP**: the held notes, spread over OCTAVES, form a pool. At each step the arp window's value picks a note from
  that pool, so the curve *is* the pattern. Zoom or pan it and the pattern changes. Modes: OFF, ON, LATCH.
* **SEQ**: the sequencer window, sampled at each step, picks a **scale degree** over RANGE octaves around the root, so
  every note is in key. The steps where the curve is roughest play (DENSITY sets how many). The rest are rests, and
  the roughest steps are loudest. While it plays, the keys **transpose by scale degrees**, so it stays in key.
* **Scales**: chromatic, major, minor, dorian, phrygian, lydian, mixolydian, locrian, harmonic minor, melodic minor,
  major and minor pentatonic, blues, whole tone, hirajoshi and in-sen, on any root. **KEY LOCK** snaps the keyboard
  to the scale too.

## Controls

| Control | What it does |
| --- | --- |
| **K1 / K2 / K3 / K4** on a fractal page | **ZOOM / X (left-right) / Y (up-down) / FUNCTION** |
| SELECT / ALGO / PRESET on a fractal page | MORPH / DETAIL (octaves or iterations: brightness) / EDGE (fold, clip, wrap) |
| SEL, held | fine steps for any knob |
| HOME | the oscillator's fractal page |
| LFO, ARP, SEQ | that part's fractal page; press again (or EDIT) for its settings |
| ENV | ATTACK, DECAY, SUSTAIN, RELEASE |
| FX | CUTOFF, RESO, FLT ENV, DRIVE; top encoders: DELAY time, REPEAT, MIX |
| GLO | SCALE, ROOT, TEMPO, KEY LOCK; top encoders: SWING, VOICES, THEME |
| PLAY | start or stop the sequencer |
| REC | arpeggiator on or off |
| OCT- / OCT+ | keyboard octave (±3) |
| SAVE | store everything (lit when there are unsaved changes) |
| Keys | play with velocity; the keys light with every note that sounds |
| MIDI | USB/TRS notes in (pitch bend ±2), and every played or generated note out over USB |

Settings pages:

| Page | K1 | K2 | K3 | K4 | SELECT | ALGO |
| --- | --- | --- | --- | --- | --- | --- |
| LFO | RATE | DEPTH | DEST | SYNC | | |
| ARP | ARP (off/on/latch) | RATE | OCTAVES | GATE | STEPS | |
| SEQ | STEPS | RATE | RANGE | DENSITY | GATE | KEYS (transpose/play) |

## Build, test, install

### Host harness (no hardware, no JieLi toolchain)

Needs a C compiler and Python 3 with Pillow (and numpy for the audio checks). It also needs an fm1-base checkout for
the UI fonts.

    git clone --recursive https://github.com/charlesvestal/fm1-base base
    FM1_BASE=base host/run.sh

This builds `build/host/sim` from the real `app/app.c` and `app/dsp/*.c` and runs `host/tests/*.txt`. It writes
screenshots (PNG) and recordings (WAV) to `build/host/`, then checks pitch and aliasing (`host/audio_check.py`).

### Firmware for the FM-1

FRACTAL is an [fm1-base](https://github.com/charlesvestal/fm1-base) app (on
[felucca-bsp](https://github.com/hugelton/felucca-bsp)). JieLi's toolchain is a Linux x86-64 program only. On Linux
x86-64 it runs natively. On a Mac, fm1-base runs it for you inside a linux/amd64 container.

**Linux x86-64 or an Apple-silicon Mac (M1 or later):**

    git clone --recursive https://github.com/charlesvestal/fm1-base base
    base/tools/setup_toolchain.sh               # toolchain + the AC79 SDK's files, pinned and hash-checked, into base/.toolchain
    ./build.sh                                  # -> app/build/fractal.fwsc

On the Mac, first install and start [Docker Desktop](https://www.docker.com/products/docker-desktop/) or podman. The
build finds it by itself. Docker Desktop's "Use Rosetta for x86_64/amd64 emulation" setting makes the build faster.
The container has no network and no capabilities.

**An Intel Mac, or by hand:** `setup_toolchain.sh` has no pins for Intel Macs, so fetch the two parts yourself (Docker
or podman is still needed on a Mac):

    base/tools/get_toolchain.sh                 # JieLi's clang for pi32v2, into ~/.jieli
    git clone --depth 1 --branch AC79NN_SDK_V1.2.1_2023-12-13 \
        https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK.git ~/fw-AC79_AIoT_SDK   # 3 files go into the package
    ./build.sh

`./build.sh --host` and `./build.sh --web` build fm1-base's own simulator and browser emulator of the app.

### Install

**Back up your projects and patches first.** Then either:

* use M-Flasher, or fm1-base's web installer page from a local copy (Chrome or Edge, over USB-MIDI), or
* `python3 base/tools/fm1_install.py app/build/fractal.fwsc` (needs `pip3 install mido python-rtmidi`).

The image keeps fm1-base's update entry, so you can replace it over USB like any firmware. Two failed boots in a row
drop into the chip's update mode. To return to the stock firmware, use M-VAVE's workbench
(open.m-vave.com/fm1-workbench) or Felucca's installer, which both offer the official V15. Installing custom firmware
is at your own risk.

## Source layout

| Path | What |
| --- | --- |
| `app/app.c`, `app/app.h` | The app: settings, pages, input, drawing, the fractal jobs, and the fm1-base contract |
| `app/dsp/fractal.[ch]` | The fractal functions and the window model |
| `app/dsp/synth.[ch]` | Voices, mip-mapped tables, envelopes, filter, LFO, clock, ARP/SEQ playback, delay |
| `app/dsp/music.[ch]` | Scales, quantising, the sequencer's degrees and gates |
| `app/dsp/fmath.h` | Freestanding float math (no libm on the device) |
| `app/fm1.toml`, `app/words.tsv` | fm1-base build settings; the screen reader's words |
| `host/` | The host harness: `sim.c` (platform stubs and a screen), `plat.h`, `gen_font.py`, tests, audio checks |

Device notes: all DSP is float or 32-bit integer. The pi32v2 core corrupts registers when inlined 64-bit multiplies
sit next to 16-bit loads (felucca-bsp `docs/CPU.md`), so there are none. Large buffers (tables, the delay line, the
canvas) live in the RAM pool. `app_overload` sheds a voice if the render ever runs late.

Before a public release, set your own `id_prefix` (package identity) and the site fields in `app/fm1.toml`.

## Credits and licence

FRACTAL is MPL-2.0 (see `LICENSE`). It builds on fm1-base (Charles Vestal, MPL-2.0) and felucca-bsp (Leo Kuroshita /
Hügelton Instruments, MPL-2.0), and it uses ideas from Felucca, fm1-ctl and M-VAVE's fm1_open. M-VAVE and FM-1 are
trademarks of their owners. This project is not affiliated with M-VAVE.
