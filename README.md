# FRACTAL: a fractal synthesizer firmware for the M-VAVE FM-1

FRACTAL replaces the FM-1's firmware with four instruments made of fractal mathematics and chaos, playing at once,
one per slot. **Slots 1–3 run the same engine**, whose every voice has three layers you mix:

* **the fractal oscillators**: the screen shows a window onto a fractal function, and **that window is the
  oscillator's waveform**. Zoom in, pan, move it up and down, and the sound follows. A second oscillator, and simple
  shapes, sit beside it.
* **the string**: a plucked or bowed string (Karplus–Strong) excited by an oscillator's fractal window, with a body,
  and a strum for the arpeggiator and the sequencer. FEED sends the other layers into it.
* **the attractor**: a strange attractor (Rössler, Lorenz, Thomas, Halvorsen) played in tune. One turn round the
  attractor is one period of the note. CHAOS walks the period-doubling road from a clean tone into chaos.

The three slots differ in their factory sounds: slot 1's lead with the oscillators, slot 2's with the string, slot 3's
with the attractor. **Slot 4 is DRUMS**: eight synthesized drums, each with its own shape and colour controls, and an
8-track step sequencer whose tracks can be programmed, drawn from a fractal window or spread evenly (Euclidean).

Every slot has 32 presets (16 factory sounds, 16 INIT), a filter, delay and chorus, two envelopes, two LFOs whose
shapes are fractal windows, a fractal arpeggiator and sequencer that keep every note in key, and an 8-row modulation
matrix.

| | | | |
| --- | --- | --- | --- |
| ![](docs/img/home_scope.png) | ![](docs/img/osc_weierstrass.png) | ![](docs/img/osc_mandelbrot.png) | ![](docs/img/mix_page.png) |
| ![](docs/img/layers_page.png) | ![](docs/img/string_edit8_string.png) | ![](docs/img/chaos_edit11_lorenz.png) | ![](docs/img/chaos_edit12_bif.png) |
| ![](docs/img/drums_seq_play.png) | ![](docs/img/drums_shape.png) | ![](docs/img/arp_lines.png) | ![](docs/img/matrix_row1.png) |

*(Screenshots from the host harness, which runs the real app code against a simulated FM-1.)*

> **Status:** v1 runs on the FM-1. v2 is built in phases (see [docs/PLAN-V2.md](docs/PLAN-V2.md), section 13), and
> every phase passes the host tests and the device build's checks. Phases 0–4 (the page ring, presets, the sound
> pages, the matrix) are confirmed on an FM-1. The later phases (the ARP, recording, the second oscillator, the
> engines, and Appendix F's layered engine and drum controls) are built and waiting for that confirmation, as is the
> CPU load with every layer of every slot playing.
>
> **Installing this version over an earlier v2 replaces every preset**: the banks have a new layout, so the first
> start makes each slot's factory set over the old banks. Back up first with fm1-base's `tools/fm1_backup.py` if you
> want to keep them (the file can only be restored onto the firmware that made it).

## Playing

* **Keys** play the edited slot, with velocity and pressure. They light for the notes the edited slot plays, and half
  lit for the other slots'. **OCT- / OCT+** move the edited slot's octave (±3).
* **ALGO** picks the edited slot, 1–4. The screen's colour changes with it, and every page edits that slot. A held key
  is released on the slot that started it. The other slots go on playing.
* **PRESET** steps through the edited slot's presets and loads one 0.3 s after you stop turning. The header shows the
  one it will load, dimmed. If the slot has unsaved edits, the first turn warns ("UNSAVED: TURN AGAIN").
* **PLAY** starts and stops one transport for all four slots: each slot's sequencer plays if its SEQ is on (DRUMS'
  kits have it on, so PLAY starts the beat too). A **long HOME** stops everything: every note off, the transport stopped.
* **MIDI** in over USB and TRS: channels 1–4 play slots 1–4, channel 10 the drums, any other channel the edited slot.
  Notes played and generated go out over USB, each slot on its own channel (the drums on 10).

## The screen and the knobs

The header shows the edited slot and preset (`2·07 JULIA JAMS`, `*` while edited), the scale and tempo, ▶ while the
transport runs, and a dot per slot, lit in its colour while it sounds. Its second row names the page, or shows the
value just turned, large.

**K1–K4 always edit the four values in the footer.** A value that the matrix is moving shows where it is now beside
where it is set. The encoders accelerate: turn slowly for the finest steps, spin for big moves.

**SELECT** steps through the pages (it wraps). Each button opens its group and, pressed again, the group's next page:

| Button | Pages (press again for the next) | Long press |
| --- | --- | --- |
| HOME | HOME: LEVEL, PAN, OCTAVE, GLIDE, and an oscilloscope of the sound | every note off, transport stopped |
| SAVE | SAVE: name the preset and pick where it goes; SAVE there writes | quick save over the slot's own preset |
| ARP | ARP (its window), ARP SETTINGS: RATE, GATE, STEPS, MODE | ARP on/off |
| SEQ | SEQ (its window), SEQ SETTINGS: STEPS, RATE, RANGE, DENSITY | SEQ on/off |
| REC | a press arms recording (and opens REC: STEP, NOTE, GATE, KEYS), another disarms | every step a rest |
| FX | FX1 FILTER, FX2 DELAY, FX3 CHORUS | that effect on/off (elsewhere: all three) |
| SEL | MATRIX: ROW, SOURCE, DEST, DEPTH | matrix on/off |
| ENV | ENV1 AMP, ENV2 MOD: ATTACK, DECAY, SUSTAIN, RELEASE | ENV2 on/off |
| LFO | LFO1, LFO1 SETTINGS, LFO2, LFO2 SETTINGS: RATE, SYNC, RETRIG, PHASE | that LFO on/off |
| EDIT | the engine's own pages (below) | on an EDIT page: RANDOMIZE (again within 3 s: undo); on an LFO, ARP or SEQ page: edit that window |
| GLO | GLO1: SCALE, ROOT, TEMPO, LATCH; GLO2: SWING, VOICES, KEY LOCK, THEME | scale on/off |

Buttons whose function is on in the edited slot are dimly lit. SAVE is lit while the slot has unsaved edits, REC
while recording is armed.

## The layered engine (slots 1–3)

Each voice plays OSC1 and OSC2 (fractal windows, mixed on MIX), a string and an attractor, mixed on **EDIT6 LAYERS**.
A layer at 0 (and no matrix row moving it) is not computed. EDIT steps through twelve pages:

| Page | K1 | K2 | K3 | K4 |
| --- | --- | --- | --- | --- |
| EDIT1 | OSC1: ZOOM | X | Y | DETAIL |
| EDIT2 | OSC1: MORPH | MORPH2 | EDGE | FUNCTION |
| EDIT3, EDIT4 | the same for OSC2 | | | |
| MIX | OSC2's share | MODE (MIX, RING, PM) | PITCH (±24) | DETUNE |
| EDIT6 LAYERS | FRACTAL | STRING | CHAOS | FEED |
| EDIT7 TUNE | STR PITCH (±24) | CHA PITCH (±24) | NOISE (the pluck's) | EXCITE (OSC1, OSC2) |
| EDIT8 STRING | DECAY | DAMP | POSITION | STIFF |
| EDIT9 BODY | BOW | BODY | SIZE | SPREAD |
| EDIT10 STRUM | STRUM | STROKE | CHORD | RING |
| EDIT11 ATTRACTOR | SYSTEM | CHAOS | SHAPE | VIEW |
| EDIT12 ORBIT | LOCK | SYNC | FOLD | DRIFT |

LAYERS draws each layer's waveform beside its level. **FEED** sends the oscillators and the attractor into the string,
which rings with them as a resonator (the string's own level is STRING). A slot plays six voices at most while its
string layer is on, four while its attractor is. Every layer level, FEED, and the string's and attractor's main values
are matrix destinations.

### The fractal window

A window is `{function, zoom, x, y, morph, morph2, detail, edge}`. **EDIT1** edits OSC1's ZOOM, X, Y and DETAIL;
**EDIT2** its MORPH, MORPH2, EDGE and FUNCTION; **EDIT3/EDIT4** the same for OSC2; **MIX** sets OSC2's share, the MODE
(MIX, RING, PM), its PITCH (±24 semitones) and DETUNE. (To fit the memory, slots 2 and 3 keep 512 points per table
instead of slot 1's 1,024, so their lowest notes carry 256 harmonics rather than 512.)

* **1-D functions** (Weierstrass, Takagi, Cantor, Riemann, FBM) are periodic, and x is a 32-bit fixed-point position,
  so you can scroll forever. The integer-base sums (3ⁿ x, 2ⁿ x, n² x) are exact 32-bit multiplies, so zooming 24
  octaves deep (×16 million) still gives real detail. The window's height follows its contents, so every zoom level
  looks equally rough. **Y** moves the window up or down, and whatever leaves the window **folds** back in (or clips,
  or wraps: EDGE), so moving up and down is wavefolding you can see. The dim "ghost" trace is the curve before folding.
* **2-D fractals** (Mandelbrot, Julia, Burning Ship) are sampled along a horizontal **scanline** of the complex plane.
  X pans along the real axis and **Y moves the scanline**. The waveform is the smooth escape time. A minimap shows the
  set, the scanline and your window on it.
* **Simple shapes** (SINE, TRIANGLE, SAW, SQUARE, STAIRS, NOISE) follow the fractals in FUNCTION's list. MORPH takes
  their own meaning: bend, skew, hard sync, pulse width, steps, noise rate.
* Tables are built a slice at a time in the main loop, never in the audio interrupt, mip-mapped and cross-faded, so
  zooming is smooth and glitch-free. Off-harmonic (aliased) energy measures below −37 dB across the keyboard.

| Function | Formula | MORPH controls |
| --- | --- | --- |
| WEIER (Weierstrass) | Σ aⁿ cos(2π·3ⁿx) | roughness *a* |
| TAKAGI (blancmange) | Σ wⁿ·dist(2ⁿx, ℤ) | weight *w* |
| CANTOR (devil's staircase) | generalised, mirrored into a loop | the middle gap |
| RIEMANN | Σ sin(2π n²x) / nᵖ | exponent *p* |
| FBM (fractal noise) | Σ gᵒ · noise(2ᵒx), deterministic | persistence *g* |
| MANDEL (multibrot) | z ← zᵈ + c | power *d* = 2…5 |
| JULIA | z ← z² + 0.7885·e^{iθ} | angle θ |
| SHIP (Burning Ship) | z ← (\|Re z\| + i\|Im z\|)² + c | contrast |

### The string layer

A note fills a string one period long with an oscillator's window (EXCITE picks OSC1 or OSC2; plucked at POSITION,
with NOISE), and the string rings for DECAY, the same time at every pitch. DAMP darkens it, STIFF stretches the
partials sharp like a piano's, BOW keeps it sounding while the key is held, BODY and SIZE add a resonant body, SPREAD
places the strings in stereo. STR PITCH tunes it against the note. EDIT8 shows the string moving. With **STRUM** on,
each ARP step strokes every held note, and each SEQ note strokes its CHORD (TRIAD, SEVENTH, POWER), DOWN, UP,
ALTERNATE or as the window chooses; RING lets the strings ring on.

### The attractor layer

Each voice integrates its SYSTEM and plays a projection of the orbit (VIEW turns it), timed so that a turn takes a
period. **CHAOS** is the system's bifurcation parameter: a clean tone, then a sub-octave as the orbit doubles, then 4,
8 … and chaos, a breathing edge round the note, with windows of order inside. **SHAPE** is the second parameter.
**LOCK** holds the turns to the pitch (lower lets it wander), **SYNC** starts the orbit again every 1–16 turns so any
setting repeats like a wavetable, **FOLD** wavefolds, **DRIFT** wanders CHAOS slowly in each voice. CHA PITCH tunes
it against the note. EDIT11 draws the attractor live; EDIT12 draws its **bifurcation diagram** over CHAOS, worked out
while you watch, with a cursor at your setting.

| | | |
| --- | --- | --- |
| ![](docs/img/layers_page.png) | ![](docs/img/chaos_edit11_lorenz.png) | ![](docs/img/chaos_edit12_bif.png) |

### LFOs, arpeggiator, sequencer and recording

Every slot has these (DRUMS has its own sequencer and no ARP).

* **LFO1 and LFO2**: each LFO's window is read as its cycle at RATE (Hz, or synced to the tempo), free or restarted
  by each note or the first. A dot rides the curve. Route them in the MATRIX.
* **ARP** plays the notes you hold. In MODE FRACTAL the ARP window's value picks the nearest held note at each step,
  so the curve *is* the pattern; FRAC CHG plays only when the choice changes; UP, DOWN, UP-DOWN, CONVERGE, DIVERGE and
  RANDOM are the usual orders. LATCH (GLO1) keeps the notes after you let go.
* **SEQ**: the sequencer window, read at each step, picks a **scale degree** over RANGE octaves, so every note is in
  key. The roughest steps play (DENSITY sets how many) and are loudest. While it plays, the keys transpose it by scale
  degrees (KEYS TRANSPOSE) or play over it (PLAY).
* **REC**: armed with the transport stopped, each key writes the next step; armed while playing, the keys record in
  real time (a note late in a step lands on the next). On the REC page NOTE sets a step: GEN (the fractal's note),
  REST, SUSTAIN (the note before held on), or a note. The SEQ window's FUNCTION list ends with **RECORD**, which plays
  the recorded steps; any other function plays the window.
* **Scales**: chromatic, major, minor, the modes, harmonic and melodic minor, pentatonics, blues, whole tone,
  hirajoshi and in-sen, on any root. **KEY LOCK** snaps the keyboard to the scale too.

### Effects, envelopes, matrix

* **FX1 FILTER**: CUTOFF, RESO, DRIVE and TYPE (LOW, HIGH, BAND, NOTCH, PEAK, LOW24). **FX2 DELAY**: TIME (or SYNC to
  the tempo), REPEAT, MIX. **FX3**: CHORUS or FLANGER, RATE, DEPTH, MIX.
* **ENV1** shapes the level, **ENV2** is free for the matrix.
* **MATRIX**: 8 rows, each SOURCE → DEST × DEPTH. Sources: ENV1, ENV2, LFO1, LFO2, ARP, SEQ1, SEQ2, VEL, KEY,
  PRESS (key pressure), RAND. Destinations: almost every value, the windows' ZOOM, X, Y, MORPH and DETAIL among them,
  per voice where it matters.

## DRUMS (slot 4)

| Page | K1 | K2 | K3 | K4 |
| --- | --- | --- | --- | --- |
| EDIT1 KIT | TRACK | TUNE | DECAY | TONE |
| EDIT2 MIX | TRACK | LEVEL | PAN | DRIVE |
| EDIT3 SHAPE | TRACK | SWEEP | BEND | SNAP |
| EDIT4 COLOR | TRACK | NOISE | ATTACK | VELO |
| SEQ GROOVE | ZOOM | X | Y | FUNCTION (the GROOVE window) |
| SEQ SETTINGS | STEPS | RATE | FUNCTION (the track's) | DENSITY |
| REC | TRACK | STEP | VALUE | ROTATE |

* **The kit**: KICK, SNARE, CLAP, C-HAT, O-HAT (the closed hat cuts the open one), TOM, PERC and FRACTAL (a tone read
  from the GROOVE window). Keys 1–8 are the pads and pick the track the pages edit; keys 9 and up play the FRACTAL
  track at pitch. The FX pages act on the whole kit.
* **Each drum's sound**: TUNE, DECAY and TONE (KIT); LEVEL, PAN and DRIVE (MIX); **SWEEP**, how far its pitch falls
  (the kick and tom; the snare's, perc's and FRACTAL's tones; the clap's and hats' filter), up to four times more or
  less, or a rise; **BEND**, how quickly it falls; **SNAP**, a click at the hit; **NOISE**, the noise in it (and some
  in the kick and tom); **ATTACK**, a softer start of up to 50 ms; **VELO**, how much velocity sets its level (0: every
  hit the same). The bars show every drum's value, and the edited drum lights as it plays.
* **The sequencer**: 8 tracks of up to 32 steps, each step OFF, HIT or ACCENT. Each track has a FUNCTION: **RECORD**
  (its own steps), **GROOVE** (a hit where the GROOVE window, read at the track's own offset, rises above DENSITY; an
  accent well above it) or **EUCLID** (DENSITY's share of the steps spread evenly, the first an accent; ROTATE shifts
  them). The SEQ page is the grid, with the playhead and the GROOVE window behind its tracks.
* **Recording**: press REC with the transport stopped and keys 1–16 are the track's steps 1–16 (OCT+ for 17–32): each
  press goes OFF → HIT → ACCENT → OFF, and the keys light with the pattern (half lit a hit, lit an accent). While
  playing, the pads record on the step playing. Editing a GROOVE or EUCLID track turns it into RECORD with the steps
  it was playing. A long REC clears every track.

| | | |
| --- | --- | --- |
| ![](docs/img/drums_kit.png) | ![](docs/img/drums_shape.png) | ![](docs/img/drums_seq_play.png) |

## Presets

* Each slot has **32 presets**: 1–16 its factory sounds, made on the first run, and 17–32 INIT, for your own. Slot 1's
  sounds lead with the oscillators, slot 2's with the string, slot 3's with the attractor; slot 4's are drum kits.
* **SAVE** opens the SAVE page: K1 the preset to write, K2 the cursor, K3 the letter, K4 space/delete (16 letters).
  SAVE there writes; any other button leaves. A **long SAVE** saves over the slot's own preset at once.
* **RANDOMIZE** (a long EDIT on an EDIT page) draws a new sound for the edited slot, leaving its ARP, SEQ and
  recorded steps alone. A second long EDIT within 3 s undoes it.
* **Remaking the factory presets**: hold SAVE while powering on, then press SAVE. Every slot's 1–16 are made again;
  your own presets (17–32) are kept.
* **Backup**: every preset and setting to a file and back over USB with fm1-base's `tools/fm1_backup.py`.
* GLO2's header shows the CPU load while GLO2 is open.

## Build, test, install

### Host harness (no hardware, no JieLi toolchain)

Needs a C compiler and Python 3 with Pillow (and numpy for the audio checks). It also needs an fm1-base checkout for
the UI fonts.

    git clone --recursive https://github.com/charlesvestal/fm1-base base
    FM1_BASE=base host/run.sh

This builds `build/host/sim` from the real `app/app.c` and `app/dsp/*.c` and runs `host/tests/*.txt`. It writes
screenshots (PNG) and recordings (WAV) to `build/host/`, then checks them: pitch and aliasing (`audio_check.py`), the
effects and the matrix (`fx_check.py`), the string and attractor layers (`string_check.py`, `chaos_check.py`), the drums
(`drum_check.py`) and the four slots' levels (`level_check.py`).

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
| `app/app.c`, `app/app.h` | The app: settings, pages, input, drawing, the fractal jobs, and the fm1-base contract (a unity build) |
| `app/params.[ch]` | The parameter registry: every value by stable ID, its range, format and modulation |
| `app/presets.[ch]` | The stored preset, banks, INIT, the factory names and the random draw |
| `app/dsp/fractal.[ch]` | The fractal functions and the window model |
| `app/dsp/synth.[ch]` | Voices with three layers (oscillators, string, attractor) and the drums, mip-mapped tables, envelopes, filters, LFOs, clock, ARP/SEQ, the drums' sequencer, matrix, chorus, delay |
| `app/dsp/chaos.h` | The four strange attractors |
| `app/dsp/music.[ch]` | Scales, quantising, the arpeggiator's orders, the sequencer's degrees and gates |
| `app/dsp/fmath.h` | Freestanding float math (no libm on the device) |
| `app/fm1.toml`, `app/words.tsv` | fm1-base build settings; the screen reader's words |
| `host/` | The host harness: `sim.c` (platform stubs and a screen), tests, the audio checks |
| `docs/PLAN-V2.md` | v2's specification, decisions, budgets, phases and build log |
| `PLAN.md` | v1's research: the hardware, other FM-1 firmware projects, the fractal maths |

Device notes: all DSP is float or 32-bit integer. The pi32v2 core corrupts registers when inlined 64-bit multiplies
sit next to 16-bit loads (felucca-bsp `docs/CPU.md`), so there are none. Large buffers (tables, delay lines, the
canvas) live in the RAM pool. `app_overload` sheds a voice if the render ever runs late.

Before a public release, set your own `id_prefix` (package identity) in `app/fm1.toml`.

## Credits and licence

FRACTAL is MPL-2.0 (see `LICENSE`). It builds on fm1-base (Charles Vestal, MPL-2.0) and felucca-bsp (Leo Kuroshita /
Hügelton Instruments, MPL-2.0), and it uses ideas from Felucca, fm1-ctl and M-VAVE's fm1_open. M-VAVE and FM-1 are
trademarks of their owners. This project is not affiliated with M-VAVE.
