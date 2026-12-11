# FractalScope: a fractal synthesizer firmware for the M-VAVE FM-1

> **Version 3 is a major change.** Presets, settings, sequence songs and backups saved by an earlier version **do not
> load** in v3, and the web editor does not read libraries saved before v3. On the first start v3 makes a new factory
> set and new settings. v3 has **three oscillators a voice** (OSC4 is gone), an **FX CHAIN** page that sets which
> effects run and in what order, **MACROS** (MOD1–MOD4) for the matrix, **MUTE and SOLO** on the level knobs, a
> **SEQ ALL SONGS** page, and under **KEY LOCK** the keys in the key light up and the others play nothing. **v3.1**:
> any effect in any of the FX CHAIN's four places (FILTER in place 1), the pages FX1–FX4 are the places' effects, and
> each slot has its **own REVERB** in its chain. Presets saved in v3.0 are converted once when they load.

FractalScope replaces the FM-1's firmware with four instruments made of fractal mathematics and chaos, playing at once,
one per slot. **Slots 1–3 run the same engine**: every voice has **three identical oscillators**, and each oscillator
plays the FUNCTION you choose for it:

* **a fractal window**: the screen shows a window onto a fractal function, and **that window is the oscillator's
  waveform**. Zoom in, pan, move it up and down, and the sound follows.
* **a simple shape**: SINE, TRIANGLE, SAW, SQUARE, STAIRS or NOISE.
* **ETCHSKETCH**: a wave you draw with two knobs, like the toy: one moves the pen across, the other up and down.
* **STRING**: a plucked string (Karplus–Strong) that rings for DECAY at every pitch.
* **CHAOS**: a strange attractor (Rössler) played in tune: one turn round it is one period of the note, and CHAOS
  walks the period-doubling road from a clean tone into chaos.

Each oscillator after the first can be mixed in, or RING-modulate, phase-modulate (PM) or FEED the one before it: a
SQUARE feeding a STRING bows it, a SINE feeding CHAOS forces the orbit. The factory sounds are named for what they
are: slot 1 traditional instruments (piano, organs, guitars, flute, brass, strings, bells), slot 2 classic
synthesizer sounds (hoover, supersaw, acid, reese and wobble basses, sync lead, PWM pad, bell arpeggio), slot 3
strange ones built on the fractals and attractors with many modulators. **Slot 4 is DRUMS**: eight
synthesized drums, each with its own shape and colour controls, and an 8-track step sequencer whose tracks can be
programmed, drawn from a fractal window or spread evenly (Euclidean).

Every slot has 32 presets, a filter, distortion, compressor, delay and chorus, two envelopes, two LFOs whose shapes
are fractal windows (or a Lorenz attractor that never repeats), a fractal arpeggiator and sequencer that keep every
note in key, three LFOs, three envelopes and a 16-row modulation matrix. It starts with a zoom into the Mandelbrot set that you can take over and
fly with the knobs, and its HOME pages show an oscilloscope of what you hear.

**Contents:** [Shortcuts](#shortcuts) · [Installing](#installing) · [Playing](#playing) · [The screen and the knobs](#the-screen-and-the-knobs)
· [The three oscillators](#the-three-oscillators-slots-13) · [LFOs, ARP, SEQ](#lfos-arpeggiator-sequencer-and-recording)
· [Effects](#effects-envelopes-matrix) · [DRUMS](#drums-slot-4) · [Slots and MIDI](#slots-midi-the-speaker-and-the-cpu-meter)
· [Presets](#presets) · [Reference numbers](#reference-numbers) · [Troubleshooting](#troubleshooting) ·
[Building](#build-test-install) · Developers and AI assistants: [docs/DEVELOPING.md](docs/DEVELOPING.md)

## Shortcuts

**Button combinations**

| Shortcut | What it does |
| --- | --- |
| **OCT-** and **OCT+** together | Screensaver (PLAY turns its sound on and off; anything else ends it) |
| **GLO** held + **PLAY** | Start every slot's sequence from step 1 together; again stops them |
| **ENV** + **GLO**, then **PLAY** | New random sounds for every preset of every slot, names kept (**your saved ones too**) |
| Hold **SAVE** while powering on, then **SAVE** | Factory presets back (**your saved ones too**) |
| Tap **SEQ** on GLO1 or GLO5 | Tap tempo (two taps set it, up to five are averaged) |
| Any button or key during the intro | Skip it (turn a knob instead to fly the zoom) |

**Long presses**

| Hold | What it does |
| --- | --- |
| **HOME** with keys held | LATCH the held notes |
| **HOME** with no keys held | Stop everything: LATCH off, every note off, every sequence stopped |
| **PLAY** | Restart every running sequence and ARP from step 1 together |
| **SAVE** | Quick save over the slot's own preset |
| **ARP** | ARP on/off |
| **REC** | Clear the sequence: every step a rest (DRUMS: every track) |
| **FX** | FX1–FX4: that place's effect on/off; FX CHAIN: the chosen place's (elsewhere: every effect in the chain) |
| **SEL** on an LFO, ARP or SEQ page | Edit that window |
| **EDIT** | Matrix on/off |
| **GLO** | SCALE and KEY LOCK on/off for the edited slot |

**Randomize**

| Shortcut | What it does |
| --- | --- |
| Hold **SEL** on a SEL, HOME2, HOME3 or EDIT page | RANDOMIZE: a new sound for the edited slot (ARP, SEQ and recorded steps kept) |
| Hold **SEL** again within 3 s | Undo the RANDOMIZE |
| Hold **SEQ** on DRUMS' SEQ SEQUENCE or SEQ DRUM page | A new drum sequence; hold again within 3 s to undo |
| **ENV** + **GLO**, then **PLAY** | Every preset of every slot randomized (see above) |
| **Randomize** in the web editor | The same as a long SEL, with **Undo** for 3 s |

| | | | |
| --- | --- | --- | --- |
| ![](docs/img/home_scope.png) | ![](docs/img/osc_weierstrass.png) | ![](docs/img/osc_mandelbrot.png) | ![](docs/img/home2_levels.png) |
| ![](docs/img/intro_julia.png) | ![](docs/img/sketch_page.png) | ![](docs/img/string_page.png) | ![](docs/img/chaos_page.png) |
| ![](docs/img/drums_seq_drum.png) | ![](docs/img/drums_shape.png) | ![](docs/img/arp_lines.png) | ![](docs/img/matrix_row1.png) |
| ![](docs/img/intro_title.png) | ![](docs/img/lfo_chaos.png) | ![](docs/img/glo4_midi.png) | ![](docs/img/sketch_edit2.png) |

*(Screenshots from the host harness, which runs the real app code against a simulated FM-1.)*

> **Status:** v2 is complete. It runs on the FM-1 with all four slots and the drums playing, peaking at about 73 % of
> the audio budget (Appendix N's lighter render). Every part passes the host tests and the device build's checks; the last changes (the
> intro you can fly, the OSC FUNCTION and SETTINGS pages, HOME2 and HOME3, one scale for slots 1–3, two colours a
> slot, the drums' black and white keys and per-drum functions, the shared clock and long PLAY) were made after the
> last test on hardware, and GLO4
> MIDI has not been tried on one yet. Appendix M's GLO5 SYNC (MIDI clock, CC, Program Change, tap tempo), FX6
> REVERB and the screensaver are new and untried on hardware. Appendix O's LFO3 window, the LFO pages' knob order,
> SAVE going back to HOME and GLO2's meters are newer still. Appendices P and Q's SysEx, web editor and librarian
> and Program Change were tried on the FM-1 and work; Appendix R's named factory presets and Appendix S (GLO6 SCOPE,
> the drum sequence's random draw, the LFOs' longer SYNC RATEs, the key in the header) are the newest and have not
> been tried on hardware yet. Appendix T's songs (SEQ SONG) were tried on the FM-1 and work; Appendix T.2's sequence library (SEQ COPY TO LIBRARY, the
> song's SEQ column) is newer and untried on hardware, and the header's battery gauge is the newest of all. The history is in
> [docs/PLAN-V2.md](docs/PLAN-V2.md).
>
> **Upgrading from an earlier FRACTAL or FractalScope:** the first start of this one writes the new named factory set over every
> preset of every slot, **your saved ones too** (the drums' kits get new drawn sounds as well). This happens again
> with this update, once, so each named sound gets its own sequence; songs and S01–S16 are kept. Before you install,
> keep them: in the web librarian press **Get all from FM-1**, then **Save library .syx**. After the update, **Open
> .syx** there and send back the ones you want (open one in the editor and **Store** it into a free place), or
> **Send all** to have your old set back. fm1-base's `tools/fm1_backup.py` also works, but its file only restores
> onto the firmware that made it.

## Installing

**Back up your projects and patches first.** Then install `fractalscope.fwsc` (from a release, or built as below) with
**M-Flasher**, fm1-base's web installer, or `python3 base/tools/fm1_install.py fractalscope.fwsc` (needs `pip3 install mido
python-rtmidi`). To return to the stock firmware, use M-VAVE's workbench (open.m-vave.com/fm1-workbench) or Felucca's
installer, which both offer the official V15. Installing custom firmware is at your own risk.

FractalScope cannot read other firmwares' projects, patches or samples, nor the stock firmware's: it keeps its own
presets, sequences and settings in its own format. Another firmware installed afterwards does not read FractalScope's
either. Keep a backup of each firmware's data (for FractalScope: SX ALL on the SAVE page, or fm1-base's
`tools/fm1_backup.py`; see [Presets](#presets)).

On the first start it draws 32 presets for every slot (a few seconds, with a progress screen), then plays the intro:
a zoom into the Mandelbrot set and the title. Any button or key skips it. **Turn a knob instead and the zoom is yours**:
K1 zooms (in or out), K2 and K3 move it sideways and up and down, and K4 blends it toward the Julia set of the point
in the middle. It stays until you press a button or a key, which starts the synth.

## Playing

* **Keys** play the edited slot, with velocity and pressure. They light for the notes the edited slot plays, and half
  lit for the other slots'. **OCT- / OCT+** move the edited slot's octave (±3). Press **both together** for the
  screensaver (below).
* **ALGO** picks the edited slot, 1–4. The screen's colour changes with it, and every page edits that slot. A held key
  is released on the slot that started it. The other slots go on playing.
* **PRESET** steps through the edited slot's presets and loads one 0.3 s after you stop turning. The header shows the
  one it will load, dimmed. If the slot has unsaved edits, the first turn warns ("UNSAVED: TURN AGAIN").
* **GLO held + PLAY** starts all four slots' sequences together from step 1; again, with all four playing, stops them.
* **PLAY** starts and stops the edited slot's sequence. Every slot's sequence and ARP runs on one clock: start
  another slot's while one plays (or an ARP while a sequence plays) and it comes in on the next step of its own RATE,
  at the step it would have reached had it started with the first, so a beat on slot 4 and a line on slot 1 stay
  together whatever their RATE and STEPS. **Hold PLAY** to start them all again from step 1 at once: every slot whose
  sequence is playing, the edited slot's too, and every ARP that is running (the screen says "FROM STEP 1" and how
  many slots). A long HOME with no keys held stops them all.
* **LATCH**: hold notes and long-press **HOME**: the edited slot latches them, and they keep sounding after you let
  go (with the ARP on, it keeps arpeggiating them). The next chord you play replaces them. A **long HOME with no keys
  held** stops everything: LATCH off in every slot, every note off, every sequence stopped.
* **SCALE and KEY LOCK**: GLO1's SCALE and ROOT are shared by slots 1–3 (the drums have none). A **long GLO** turns
  SCALE and KEY LOCK on for the edited slot only (the keys then play only the scale's notes, and the ARP, SEQ and
  matrix stay in key); another long GLO turns both off.
* **MIDI** in over USB and the TRS jack: by default channel 1 plays slot 1, 2 slot 2, 3 slot 3 and 10 the drums; any
  other channel plays the edited slot. Change them on **GLO4 MIDI**. Notes played and generated go out over USB on the
  same channels. MIDI clock, CCs and Program Change are on **GLO5 SYNC**.
* **Tap tempo**: on GLO1 or GLO5, tap **SEQ** in time; two taps set TEMPO, up to five are averaged.
* **Screensaver**: **OCT- and OCT+ together**, or 10 minutes with nothing touched while nothing plays (no sequence,
  ARP, note or LATCH). It plays a very sparse tune (notes from each slot's SEQ window, in GLO1's scale; a drum now
  and then) on strange sounds drawn for it: long swells and tails, oscillators in RING, PM and FEED, CHAOS and STRING,
  a matrix full of deep rows from random sources to random destinations driven by very slow LFOs and envelopes,
  delay and a big reverb. A Julia set drifts and breathes with the sound. It starts **muted**:
  **PLAY** turns the sound on and off again (PLAY lit green while it is on). **Any other key**, button or knob ends
  it: the page it was on comes back, the slots' own sounds come back as they were (edited or not), and every
  sequence is stopped. That press does nothing else.

## The screen and the knobs

The header shows the edited slot and preset (`2·07 JULIA JAMS`, `*` while edited), the key in bold white while
KEY LOCK is on (`C MAJOR`; nothing while it is off, and never on DRUMS) and the tempo, ▶ while the
transport runs, and a dot per slot, lit in its colour while it sounds. Under the slots' dots, on every page, is the
**battery**: a white outline filled green by the charge, red when it is low (an empty outline until the first
reading; while the FM-1's own charger runs, the green steps up to full). Its second row names the page, or shows
the value just turned, large.

**K1–K4 always edit the four values in the footer.** A value that the matrix is moving shows where it is now beside
where it is set. The encoders accelerate: turn slowly for the finest steps, spin for big moves.

**SELECT** steps through the pages (it wraps). Each button opens its group and, pressed again, the group's next page:

| Button | Pages (press again for the next) | Long press |
| --- | --- | --- |
| HOME | HOME1 MAIN: LEVEL, PAN, OCTAVE, GLIDE; HOME2 LEVELS (the three oscillators and the slot's VOLUME) and HOME3 TUNING; HOME4 MACROS: MOD1–MOD4; each with an oscilloscope of the sound | keys held: LATCH on; none held: LATCH off, every note off, transport stopped |
| SAVE | SAVE: name the preset and pick where it goes; SAVE there writes and goes back to HOME | quick save over the slot's own preset (then HOME) |
| ARP | ARP (its window), ARP SETTINGS: RATE, GATE, STEPS, MODE; ARP STRUM: STRUM, STROKE, CHORD, RING | ARP on/off |
| SEQ | SEQ (its window), SEQ SETTINGS: STEPS, RATE, RANGE, DENSITY (DRUMS: SEQUENCE and DRUM), SEQ SONG: ENTRY, PRESET, SEQ, BARS, SEQ ALL SONGS (the four slots' songs side by side; K1 scrolls), SEQ COPY TO LIBRARY: SOURCE, DEST, UNTIL, COPY | DRUMS' SEQ pages: a new drum sequence (again within 3 s: undo); SEQ SONG and SEQ COPY TO LIBRARY: the song on or off (on SEQ SONG a long SEL copies the entry); elsewhere none (PLAY starts and stops the sequence) |
| REC | a press arms recording (and opens REC: STEP, NOTE, GATE, KEYS), another disarms | every step a rest |
| FX | FX CHAIN: PLACE, EFFECT, DRY/WET, ON; FX1–FX4: the effect in each place (an empty place is passed over) | FX1–FX4: that effect on/off; FX CHAIN: the place's effect on/off (elsewhere: every effect in the chain) |
| SEL | the oscillators' pages, OSC1 FUNCTION, OSC1 SETTINGS … OSC3 SETTINGS (DRUMS: its EDIT1–EDIT4) | on a SEL or EDIT page: RANDOMIZE (again within 3 s: undo); on an LFO, ARP or SEQ page: edit that window |
| ENV | ENV1 AMP, ENV2 MOD, ENV3 MOD: ATTACK, DECAY, SUSTAIN, RELEASE | (none: on while a matrix row uses it) |
| LFO | LFO1, LFO2, LFO3 (each its window: FUNCTION, ZOOM, X, Y), each with its SETTINGS: RATE, SYNC, RETRIG, PHASE | (none: on while a matrix row uses it) |
| EDIT | MATRIX (16 rows, 8 shown: ROW scrolls): ROW, SOURCE, DEST, DEPTH | matrix on/off |
| GLO | GLO1: SCALE, ROOT (slots 1–3), TEMPO, SWING; GLO2 SLOTS: each slot's output on a meter (M: muted, S: soloed), the four slots' levels (a quick flick: SOLO or MUTE); GLO3: SLOT, COLOUR1, COLOUR2, SPEAKER, the CPU meter; GLO4 MIDI: each slot's channel; GLO5 SYNC: CLOCK, CC, PROGRAM, TEMPO; GLO6 SCOPE: CHANNELS, LISSAJOUS, TIME, GAIN | SCALE and KEY LOCK on/off (with KEY LOCK the keys in the key glow and the others play nothing) |

Buttons whose function is on in the edited slot are dimly lit (ENV and LFO: while a matrix row uses ENV2, ENV3 or an
LFO). SAVE is lit while the slot has unsaved edits, REC while recording is armed.

**ENV + GLO** together asks *are you sure you want to randomize all presets?*: **PLAY** says yes, any other button or
key no. Yes draws a new sound for every preset of every slot, each keeping its name, and every slot loads its new
sound (edits you haven't saved go).

**HOME1, HOME2 and HOME3** show an oscilloscope of the sound (both channels mixed), on a green screen with a graticule of 8 × 4
divisions. While the edited slot plays a note it triggers on a rising zero crossing and shows two cycles of it, so a
held note stands still (the readout names the note and says TRIG RISE); otherwise it runs free at 1 ms a division
(AUTO). The trace scales to the recent peak, shown in dB, and the last trace glows faintly behind the new one.

**GLO6 SCOPE** shows the same oscilloscope, larger, and sets how every scope draws (the settings keep it):

* **CHANNELS**: **L+R**, one trace of both channels mixed, or **L/R**, the left channel above in green and the right
  below in amber, each in its own half.
* **LISSAJOUS**: **ON** draws the left channel across and the right channel up, the right a quarter of the note's
  period later (90 degrees), so a sine in both draws a circle, a stereo sound spreads into a shape, and a sound in
  only one channel draws a line.
* **TIME**: **AUTO** (two cycles of a held note, else 1 ms a division), **1 CYCLE** or **4 CYCLES** of the note, or a
  fixed **0.5 MS**, **1 MS** or **2 MS** a division (still triggered by a held note). With LISSAJOUS it sets how long
  a piece of the sound is drawn.
* **GAIN**: **AUTO** scales the trace to the recent peak; **0 DB**, **+6 DB**, **+12 DB** or **+24 DB** fix it, so
  you can see how loud one sound is against another.

| ![](docs/img/scope_split.png) | ![](docs/img/scope_xy.png) |
| --- | --- |

## The three oscillators (slots 1–3)

Each voice plays OSC1–OSC3 (8 voices a slot). An oscillator whose LEVEL is 0 (and that no matrix row moves, and that
modulates none that sounds) is not computed, so a sound costs only what it uses. **HOME** has the mix pages after
HOME1; **SEL** steps through the six oscillator pages:

| Page | K1 | K2 | K3 | K4 |
| --- | --- | --- | --- | --- |
| HOME2 LEVELS | OSC1 LEVEL | OSC2 LEVEL | OSC3 LEVEL | VOLUME (the slot's LEVEL; a quick flick: SOLO or MUTE) |
| HOME3 TUNING | OSC (which one K2–K4 edit) | PITCH (±24) | DETUNE (±50 cents) | MODE (MIX, RING, PM, FEED) |
| OSC1 FUNCTION | FUNCTION | ZOOM | X | Y |
| OSC1 SETTINGS | MORPH | MORPH2 | EDGE | DETAIL |
| OSC2, OSC3 | the same, FUNCTION then SETTINGS | | | |

The page's header names the oscillator, the page and its function (`OSC2 SETTINGS STRING`). **MODE** says what
OSC2 or OSC3 does with the oscillator before it: **MIX** adds it at its LEVEL; **RING** multiplies the one
before by it; **PM** bends the one before's phase; **FEED** bends its frequency (FM), drives a STRING (it rings as a
resonator while the key is held) or forces a CHAOS orbit. In RING, PM and FEED the LEVEL is the depth and the
oscillator is not heard itself. The knob names follow the function (a STRING's FUNCTION page reads POSITION, DRIVE, PLUCK).
Every LEVEL and PITCH is a matrix destination.

### The fractal window

A window is `{function, zoom, x, y, morph, morph2, detail, edge}`, edited on the oscillator's two pages.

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
* Tables (512 points a cycle) are built a slice at a time in the main loop, never in the audio interrupt,
  mip-mapped and cross-faded, so zooming is smooth and glitch-free. Off-harmonic (aliased) energy measures below
  −37 dB across the keyboard.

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

### ETCHSKETCH

A wave of 32 points, each one of 16 levels, that you draw. On the oscillator's first page **K1 PEN X** moves the pen
across (every column it passes takes the pen's height, so a turn draws a line), **K2 PEN Y** moves it up and down,
**K3 SMOOTH** joins the points as STEPS, LINES or CURVES, and **K4 SHAKE** fades the drawing a quarter of the way
flat with each turn, like shaking the toy. A new ETCHSKETCH starts as a sine. On the second page **K1 RANDOM** draws
a new random wave with each detent (a few levels joined by curves) and **K2 RESET** starts again from the sine.

The drawing is saved with the preset. If you turn the window's FUNCTION to something else and back to ETCHSKETCH,
your drawing comes back: each slot keeps its last drawing for each window (OSC1–OSC3, LFO1–LFO3, ARP, SEQ), and keeps
it through a power cut. An LFO's window can be an ETCHSKETCH too.

### STRING

A note plucks a string one period long and it rings for **DECAY** (0.1–20 s, the same at every pitch). **DAMP**
darkens it as it rings, **POSITION** is where it is plucked (in the middle the even harmonics vanish), **PLUCK** how
bright the pluck is, **DRIVE** pushes it into the EDGE (fold, clip or wrap). Fed by the next oscillator (MODE FEED),
it sustains like a bowed string. With **STRUM** on (the ARP's third page, ARP STRUM: STRUM, STROKE, CHORD, RING),
each ARP step strokes every held note, and each SEQ note strokes its CHORD (TRIAD, SEVENTH, POWER), DOWN, UP,
ALTERNATE or as the window chooses; RING lets the strings ring on.

### CHAOS

A Rössler attractor integrated at the note's rate, a turn a period. **CHAOS** is its bifurcation parameter: a clean
tone, then a sub-octave as the orbit doubles, then 4, 8 … and chaos, a breathing edge round the note. **SHAPE** blends
the output from the orbit's x toward its spikier z, **TEXTURE** changes the orbit's spiral, **SEED** where a note
starts on it, **DRIVE** pushes it into the EDGE. The window draws two turns of the orbit as the values make it.

| | | |
| --- | --- | --- |
| ![](docs/img/string_page.png) | ![](docs/img/sketch_page.png) | ![](docs/img/chaos_page.png) |

### LFOs, arpeggiator, sequencer and recording

Every slot has these (DRUMS has its own sequencer and no ARP).

* **The LFOs and envelopes switch themselves**: an LFO, ENV2 or ENV3 runs while a MATRIX row uses it and is off
  otherwise, so an unused one costs nothing (ENV1 always shapes the level).
* **LFO1, LFO2 and LFO3** are the same: each LFO's window is read as its cycle at RATE, free or restarted by each
  note or the first. Its page's knobs are the oscillators': **K1 FUNCTION, K2 ZOOM, K3 X, K4 Y** (a long SEL edits
  MORPH, MORPH2, EDGE and DETAIL). Its SETTINGS page has RATE, SYNC, RETRIG and PHASE. RATE goes from **0.001 Hz to
  100 Hz**: below 0.1 Hz it shows the cycle's length instead (10 S up to 1000 S, about 17 minutes), and from about
  20 Hz up an LFO starts to buzz in the sound. SYNC sets it to the tempo instead, from **32 BAR** (one cycle in 32
  bars) to **1/64** (16 cycles a bar). A dot rides the curve. Route them in
  the MATRIX.
* **CHAOS LFO**: the last function in an LFO's FUNCTION list (one step back from the first) is **CHAOS**, a Lorenz
  attractor. It never repeats: it circles one lobe, then jumps to the other at moments you can't predict, so it makes
  modulation that wanders like a hand on a knob. RATE sets how fast it goes round (about one turn of a lobe per cycle),
  **MORPH (CHAOS)** how wild it is, **MORPH2 (SHAPE)** blends from the side-to-side x to the spikier z, **SEED** (X)
  where it starts when the LFO restarts (RETRIG), **DRIVE** (Y) its gain, clipped. The page draws its value over the
  last 4 seconds.
* **ARP** plays the notes you hold. In MODE FRACTAL the ARP window's value picks the nearest held note at each step,
  so the curve *is* the pattern (a basic shape, SQUARE say, can zoom **out to 8 cycles**, ZOOM 2^-3.00, so a step
  pattern repeats inside the window; the same goes for the LFO and SEQ windows); FRAC CHG plays only when the choice
  changes; UP, DOWN, UP-DOWN, CONVERGE, DIVERGE and
  RANDOM are the usual orders. **LATCH** (a long HOME while you hold the notes) keeps them after you let go; a long
  HOME with no keys held turns it off and silences the slot at once.
* **SEQ**: its page's knobs are the LFOs' and the oscillators': **K1 FUNCTION, K2 ZOOM, K3 X, K4 Y** (the ARP page
  keeps ZOOM, X, Y, FUNCTION). The sequencer window, read at each step, picks a **scale degree** over RANGE octaves, so every note is in
  key. The roughest steps play (DENSITY sets how many) and are loudest. While it plays, the keys transpose it by scale
  degrees (KEYS TRANSPOSE) or play over it (PLAY).
* **REC**: armed with the transport stopped, each key writes the next step; armed while playing, the keys record in
  real time (a note late in a step lands on the next). On the REC page NOTE sets a step: GEN (the fractal's note),
  REST, SUSTAIN (the note before held on), or a note. The SEQ window's FUNCTION list ends with **RECORD**, which plays
  the recorded steps; any other function plays the window.
* **Scales**: chromatic, major, minor, the modes, harmonic and melodic minor, pentatonics, blues, whole tone,
  hirajoshi and in-sen, on any root: one for slots 1–3 (GLO1). **KEY LOCK** (a long GLO, with SCALE, for the edited
  slot) snaps the keyboard to the scale too.

### Songs (SEQ SONG)

![The SEQ SONG page playing](docs/img/song_playing.png)

Each slot, the drums too, has a **song**: a list of up to **32 entries**, each a **preset** of the slot (or **REST**,
or **SAME**), a **sequence** and a number of **bars** (1–64, of 4 beats). With the song on, the slot plays the first
entry's preset and sequence for its bars, then the next entry's, and so on, and after the last entry it starts again
from the first. Each entry starts at its sequence's step 1. A REST keeps the preset loaded but lets the sequence step
silently. **SAME** keeps the sound that is playing (no preset loaded, edits kept, no tables rebuilt) and changes only
the sequence, so one sound can play several patterns without saving it into several presets.

* The third SEQ page, **SEQ SONG**, lists the entries (the playing one marked `>`, with a bar showing how far through
  its bars it is). **K1 ENTRY** picks one (one past the last is END), **K2 PRESET** sets it (END, REST, SAME, 01–32;
  on END the first turn gives the slot's preset, so turning K2 there makes the song longer), **K3 SEQ** its sequence,
  **K4 BARS** its length (fast turns go 4 at a time).
* **K3 SEQ** picks any of the slot's sequences: **P01–P32**, the sequence saved in that preset, or **S01–S16**, the
  slot's sequence library (below). The column shows **OWN** when it is the entry's own preset's sequence (for SAME,
  the preset of the nearest entry above that names one), so moving an entry to another preset takes OWN with it.
* A **long SEQ** on the page (or on SEQ COPY TO LIBRARY) turns the slot's song on or off; a **long SEL** copies the
  entry in after itself; a **long REC** deletes it.
* The header shows the song's length, **TOTAL - 16 BARS** (every entry's bars, RESTs included), left of the battery.
* **One sound, several patterns**: make each pattern on the SEQ pages and save it (SAVE on SEQ COPY TO LIBRARY puts
  the slot's sequence into an S place), or copy one place's sequence to others with K4 COPY; then give the song
  entries SAME and the sequences you want.
* **PLAY** starts the edited slot's song from entry 1. If another slot is already playing, its step 1 waits for the
  clock's next bar line, so the song lines up. **GLO + PLAY** starts every slot's sequence, and every song that is
  on, from entry 1 together; a **long PLAY** does the same for the slots that were playing.
* An entry that changes to a different preset loads it a step before its first bar, so **edits you haven't saved
  are replaced** (an entry with SAME, or the same preset as the one before, keeps them). Its oscillators' tables are
  rebuilt as the bar starts, so a new preset's first notes may glide in from the old waveform.
* A song that is off, or has no entries, leaves the sequence as it was. The songs are kept with the settings (not in
  the presets), so saving a preset doesn't change them.

### Copying sequences (SEQ COPY TO LIBRARY)

![SEQ COPY TO LIBRARY asking before a copy](docs/img/seqlib_copy.png)

A slot's **sequence** is its SEQ window and recorded steps with STEPS, RATE, RANGE, DENSITY, GATE, KEYS and SOURCE
(DRUMS: STEPS, RATE, DENSITY and the eight tracks' steps, FUNCTION, ZOOM/HITS, X/ROTATE and Y). The sound, the ARP and
everything else stay with the preset. Each slot has 48 places for sequences: **P01–P32**, the sequence saved in
each of its presets, and **S01–S16**, 16 more (the library).

* The fourth SEQ page, **SEQ COPY TO LIBRARY**, looks like SEQ SETTINGS: the slot's sequence as it plays, and four
  knobs. **K1 SOURCE** is the place to copy from (the page opens on the slot's own preset's, shown as **OWN**),
  **K2 DEST** the first place to copy to, **K3 UNTIL** the last
  (from the place after DEST up to S16; `--` copies to DEST alone), so one sequence can fill several places at once.
* **K4 COPY**: turn it clockwise once and the header asks (`SURE? TURN AGAIN`, with the places); turn it clockwise
  again (within 5 s) to copy, and the header says how many places were written. Turning it anticlockwise, or any
  other knob, cancels. The source itself is skipped if it is in the range.
* Copying to a **P** place changes that preset's saved sequence and nothing else of it (its sound and name stay).
  If a place you copy to is the one the slot is playing (its own preset's, or the S place it came from), the copy
  plays at once.
* **SAVE** on this page puts the slot's sequence as it is now (edits and all) into DEST when DEST is an **S** place.
  A **P** place is its preset's: save the preset (the SAVE page) to change it, or copy into it.
* A **long SEQ** turns the slot's song on or off, as on SEQ SONG.
* The library is kept in two store objects of its own and is part of fm1-base's backup (v3 refuses a backup made
  before v3). SysEx dumps and the web editor don't carry it yet.

### Effects, envelopes, matrix

![FX CHAIN: FILTER, DIST, REVERB and CHORUS](docs/img/v3_fxchain.png)

* **FX CHAIN** (v3; the FX button's first page) is a list of four places the slot's sound passes through in order.
  **K1 PLACE** picks one, **K2 EFFECT** puts FILTER, DIST, COMP, CHORUS, DELAY, REVERB or nothing (`--`) there, **K3
  DRY/WET** is that effect's MIX and **K4 ON** turns it on or off (a long FX does too). Each effect can be in one
  place only: the ones already in another place are passed over. **FILTER** is each voice's own filter, so it only
  goes in place 1 and always runs first (its DRY/WET shows `--`). **Only an effect that is in the list and on runs**,
  so an empty or off place costs nothing. A delay or reverb taken out of the chain lets its tail die away rather than
  stop. After the four places come the slot's LEVEL and PAN.
* **FX1–FX4** are the four places: each shows the page of the effect in that place, titled by its place. An empty
  place has no page: FX and SELECT pass over it. An effect that is off has its values in grey.
* **FILTER**: CUTOFF, RESO, DRIVE and TYPE (LOW, HIGH, BAND, NOTCH, PEAK, LOW24). Not in the chain, or off, the voices
  are unfiltered. **DELAY**: TIME (or SYNC to the tempo), REPEAT, MIX. **CHORUS**: CHORUS or FLANGER, RATE, DEPTH, MIX.
* **DIST**: TYPE (**FUZZ** a hard soft-clip, **FOLD** loud parts folded back, **CRUSH** fewer bits and held
  samples), AMOUNT (0: off), TONE (a low-pass after it, 500 Hz to 20 kHz), MIX with the dry sound. More AMOUNT changes
  the tone more than the loudness.
* **COMP**: AMOUNT (0: off; up to a −30 dB threshold at 8:1, half the loss made back), ATTACK (0.1–50 ms),
  RELEASE (20 ms–1 s), MIX (parallel compression). Its page draws the level curve and the gain now.
* **REVERB** (v3.1): **each slot has its own**, a smaller one than v3.0's shared reverb. **SIZE** (0.3–6 s, how long
  the tail takes to fall 60 dB), **TONE** (dark to bright) and **MIX** (dry to wet; the matrix and CC 91 can move it)
  are the preset's. Put in a place with MIX at 0, it comes in at 25 %. Its page draws the tail and every slot's MIX.
* **ENV1** shapes the level; **ENV2** and **ENV3** are free for the matrix (each voice its own). They are only worked
  out while a matrix row uses them, so they cost nothing otherwise; their pages say when none does.
* **MATRIX** (EDIT's page): **16 rows**, each SOURCE → DEST × DEPTH. The page shows 8 at a time: turn ROW (K1) past
  the last one shown and it scrolls (the bar at the right edge shows where you are). SOURCE (K2) turns through OFF,
  VEL, KEY, PRESS (key pressure), ENV1–ENV3, LFO1–LFO3, WHEEL, MOD1–MOD4, RAND, then ARP, SEQ1 and SEQ2. Destinations: almost every value, the windows' ZOOM, X,
  Y, MORPH and DETAIL among them, per voice where it matters, and rows 1–8's depths (M1–M8).
* **MACROS** (v3): **HOME4 MACROS** has four knobs, **MOD1–MOD4** (0–100 %), that are matrix sources: give a row
  SOURCE MOD1 and a DEST, and K1 on HOME4 plays it live. They are saved in the preset, and CC 114–117 set them.

| HOME4 MACROS | MUTE and SOLO (HOME2's VOLUME) | SEQ ALL SONGS |
| --- | --- | --- |
| ![](docs/img/v3_macros.png) | ![](docs/img/v3_solo.png) | ![](docs/img/v3_songs.png) |

* **MUTE and SOLO** (v3): on **HOME2 LEVELS** K4 is the slot's **VOLUME**, and on **GLO2 SLOTS** K1–K4 are the four
  slots'. Turn slowly to set the level; a **quick flick clockwise** (four detents in a fraction of a second) **SOLOs**
  the slot, a **quick flick anticlockwise MUTEs** it, and the same flick again turns it off. The level is left as it
  was before the flick. While any slot is soloed only soloed slots are heard. GLO2's meters show **M** and **S**;
  mute and solo are not saved.
* **SEQ ALL SONGS** (v3) shows the four slots' songs side by side, each entry's preset and bars, the playing entry
  marked; a column is dim while its song is off. K1 scrolls.
* **KEY LOCK's keys** (v3): with KEY LOCK on (a long GLO), the keys whose notes are in the key glow and the others
  stay dark and **play nothing** (before v3 they were moved to the nearest note in the key).

| LFO3 (its window a SQUARE) | ENV3 | The matrix, rows 6–13 of 16 |
| --- | --- | --- |
| ![](docs/img/lfo3_page.png) | ![](docs/img/env3_page.png) | ![](docs/img/matrix_16.png) |

## DRUMS (slot 4)

| Page | K1 | K2 | K3 | K4 |
| --- | --- | --- | --- | --- |
| EDIT1 KIT | TRACK | TUNE | DECAY | TONE |
| EDIT2 MIX | TRACK | LEVEL | PAN | DRIVE |
| EDIT3 SHAPE | TRACK | SWEEP | BEND | SNAP |
| EDIT4 COLOR | TRACK | NOISE | ATTACK | VELO |
| SEQ SEQUENCE | STEPS | RATE | DENSITY | SWING (GLO1's) |
| SEQ DRUM | FUNCTION | ZOOM (EUCLID: HITS) | X (EUCLID and RECORD: ROTATE) | Y (a fractal's) |
| REC | TRACK | STEP | VALUE | ROTATE |

* **The kit**: KICK, SNARE, CLAP, C-HAT, O-HAT (the closed hat cuts the open one), TOM, PERC and FRACTAL (a tone read
  from the slot's fractal window). **The black keys** (F#3 to A#4) play the eight drums and pick the drum the pages
  and the white keys edit; they light while a drum sounds, the picked one half lit. **The white keys** are the picked
  drum's steps 1–16: each press turns a step on or off, and they light with the pattern (half lit a
  hit, lit an accent or the playhead). **With more than 16 steps**, the top **F#** shows steps 17–32 on the white
  keys, and the top **C#** or **D#** shows steps 1–16 again (OCT+ and OCT- do the same). The key for the half shown
  is half lit, and a bar above the grid marks it. The FX pages act on the whole kit.
* **Each drum's sound**: TUNE, DECAY and TONE (KIT); LEVEL, PAN and DRIVE (MIX); **SWEEP**, how far its pitch falls
  (the kick and tom; the snare's, perc's and FRACTAL's tones; the clap's and hats' filter), up to four times more or
  less, or a rise; **BEND**, how quickly it falls; **SNAP**, a click at the hit; **NOISE**, the noise in it (and some
  in the kick and tom); **ATTACK**, a softer start of up to 50 ms; **VELO**, how much velocity sets its level (0: every
  hit the same). The bars show every drum's value, and the edited drum lights as it plays.
* **The sequencer**: 8 tracks of up to 32 steps, each step OFF, HIT or ACCENT. **SEQ SEQUENCE** sets the whole
  sequence: STEPS, RATE, DENSITY (how many steps the fractal tracks play) and SWING. **SEQ DRUM** sets one drum's
  track; play its black key to pick it. K1 sets its FUNCTION: **RECORD** (its own steps; K3 ROTATE shifts them),
  **EUCLID** (K2 HITS spread evenly, the first an accent; K3 ROTATE shifts them) or any of the fractals and shapes,
  WEIER to NOISE: a window of its own, a hit where the curve rises above DENSITY and an accent well above it. For
  those, K2 **ZOOM** goes in, or out past 0 to -48, where the window holds 8 cycles of the function and the hits
  spread through the steps (MANDEL, JULIA and SHIP stop at 0); K3 **X** moves along it; K4 **Y** moves the curve
  (up: fewer hits, down: more, -32 to 31). The grid shows each track's
  function as R, E or F, the fractal tracks' curves behind their steps, and the playhead.
* **A new drum sequence**: hold **SEQ** on SEQ SEQUENCE or SEQ DRUM. KICK and SNARE always play steadily, as EUCLID
  or RECORD: the kick on every beat, or on 1 and 3 with a push before the next bar, the snare on the backbeat
  (sometimes with a ghost note). Each other drum is left blank or gets EUCLID or a fractal with random settings (the
  hats are seldom blank). STEPS, RATE, DENSITY, SWING and the kit's sounds stay. Hold SEQ again within 3 s to undo.
* **Recording**: a white key always edits the picked drum's steps; on the REC page VALUE makes the last step pressed
  an accent. Armed while playing, the black keys record on the step playing. Editing a EUCLID or fractal track turns
  it into RECORD with the steps it was playing. A long REC clears every track.

| | | |
| --- | --- | --- |
| ![](docs/img/drums_kit.png) | ![](docs/img/drums_seq.png) | ![](docs/img/drums_rec.png) |

## Slots, MIDI, the speaker and the CPU meter

* **GLO2 SLOTS**: a meter for each slot's output, in its colour (from −48 dB up; white past full scale), with its
  peak held a second and shown in dB below. K1–K4 are the four slots' LEVELs (each its HOME LEVEL), so you can mix
  them without changing slot.
* **GLO3**: **SLOT** picks a slot, **COLOUR1** and **COLOUR2** its main and second colours, each one of 32 (the
  swatches show the four slots, the strip the 32 colours); **SPEAKER**: **STEREO** (the default) or **MONO** (the same mix on
  both sides; **MONO INV** puts the right side upside down). It applies only while nothing is plugged into the jack;
  headphones always get stereo. The FM-1 has one speaker, so PAN is heard on headphones only.
* **GLO4 MIDI**: **SLOT 1**, **SLOT 2**, **SLOT 3** and **DRUMS**, the MIDI channel each listens on (1–16 or OFF;
  1, 2, 3 and 10 to start with). Two slots on one channel play together, layered. A channel no slot has plays the
  edited slot. A light beside each slot flashes as its messages arrive. Notes, pitch bend, channel pressure (the
  matrix's PRESS) and All Notes Off (CC 123 or 120) are received; notes go out over USB on the slot's channel.
* **GLO5 SYNC**: **CLOCK**: **INTERNAL** (its own tempo, nothing sent), **SEND** (24 ticks a beat out over USB, all
  the time, with Start when PLAY starts the transport and Stop when it stops) or **FOLLOW** (another device's clock,
  over USB or TRS, drives every sequence and ARP: its tempo shows in the header as `EXT 124`, and DELAY's SYNC time
  follows it; Start starts the sequences PLAY has turned on from step 1, Stop pauses them, Continue and Song Position
  resume at the bar; with no clock coming in the sequences wait, the ARPs play at the tempo last measured). Hold PLAY
  does nothing while following. **CC**: **OFF**, **IN** (the default) or **IN + OUT**; **PROGRAM**: **128** (the
  default) — Program Change n on any channel loads slot n / 32's preset n % 32 + 1 (0–31 slot 1, 32–63 slot 2, 64–95
  slot 3, 96–127 slot 4) and makes it the edited slot; **SLOT** — 0–31 loads preset 1–32 on that channel's slot; or
  **OFF**. With 128 or SLOT, a preset picked with PRESET sends its Program Change the same way. **TEMPO** as on GLO1 (tap SEQ here too).
* **CCs received** (on a slot's channel): 64 sustain pedal, 1 mod wheel (the matrix's **WHEEL** source), 74 CUTOFF,
  71 RESO, 7 LEVEL, 10 PAN, 5 GLIDE, 73 ATTACK, 75 DECAY, 72 RELEASE, 76 LFO1 RATE, 77 LFO2 RATE, 78 LFO3 RATE, 91 REVERB MIX, 92 DELAY MIX, 93
  CHORUS MIX, 94 DIST AMOUNT; 20–23 the four knobs of the page shown (the edited slot); 102–113 OSC1–OSC3's ZOOM, X,
  Y and MORPH (slots 1–3), 114–117 MOD1–MOD4. A CC sets the value at that place in its range. With **IN + OUT**, turning a value of that
  map (not 20–23) sends its CC on the slot's channel.
* **The CPU meter** (GLO2 and GLO3's header, large on GLO3): **AUDIO LOAD** is how much of each audio block the
  sound takes (PEAK its highest), **XRUNS** how many blocks came too late (a click), and **SHED** how many times the
  sound ran late and dropped its oldest voice to catch up. A few SHEDs are a voice cut short; XRUNS are clicks.
* **The worst block** (GLO3, under the meter): the slowest audio block of the last 10 seconds, **IN** what the FM-1's
  main loop was doing when it came (**DRAW** the screen, **TABLES** fractal tables being built, **MATRIX**, **INPUT**,
  **STORE** the flash, **SYSEX**, **SAVER** the intro or screensaver, **IDLE** the platform's own work), **ON** the page
  open, and **EVER** the worst since the start. Then what the sound was doing in it: **VOICES**, **NOTES** started,
  **SLOTS** and **DRUMS** sounding, **REVERB**, and how many oscillators ran each way: **TABLE** the fast loop, **FADE**
  a table fading into a new one (a moving window), **SLOW** the sample-by-sample path (PM, FEED, WARP, NOISE, very high
  notes), **STRING**, **CHAOS**. **BY STAGE** (the last second): the average load of the blocks that came while the
  main loop was doing each thing, for the three it did most; if DRAW or TABLES is clearly higher than IDLE, that work
  is slowing the sound down. **TIME** (the last second's average, of each block): **VOICES** (the oscillators, the
  filter, the envelopes), **DRUMS**, **FX** (the four slots' DRIVE, DIST, COMP, chorus and delay), **REV**, **CTRL**
  (the LFOs, the matrix, the clock) and **REST**.
* **SHED** now cuts a voice only when the load stays high (8 blocks in a row over 90 %, or the average over 95 %), and
  a block that runs late is played whole while the next one catches up (fm1-base's `audio_ahead`: 5.8 ms more
  latency).
* **A log on the computer:** the web editor's **Performance** tab asks the FM-1 for a report every second (SysEx
  PERF) and draws the load; **Save log .csv** downloads it, one line a second with that second's worst block, each
  part's time (average and most) and the load by stage. The
  firmware also keeps fm1-base's debug stats (the longest render, the longest the interrupts were held, the longest
  main-loop pass, and the worst block's bytes) in flash every 5 minutes: `base/tools/fm1_remote.py stats`.

| | | | |
| --- | --- | --- | --- |
| ![](docs/img/fx4_dist.png) | ![](docs/img/fx5_comp.png) | ![](docs/img/fx6_reverb.png) | ![](docs/img/glo2_meters.png) |
| ![](docs/img/glo3_load.png) | ![](docs/img/glo4_midi.png) | ![](docs/img/glo5_follow.png) | ![](docs/img/saver_a.png) |
| ![](docs/img/saver_b.png) | | | |

## Presets

* Each slot has **32 presets**. Slots 1–3's are **named sounds that sound like their names**: DEEP BASS plays two
  octaves down with saws and a square through a low-pass filter, BELL ARP has the arpeggiator on and a bell that
  decays fast to a low sustain and rings on after you let go, the church and jazz organs ignore velocity, the pads
  swell in slowly. Each has a **sequence of its own**, drawn when the set is made (its SEQ window, STEPS of 4, 8, 16
  or 32, RATE, RANGE, DENSITY and GATE), so PLAY gives every preset a different pattern.

  ![](docs/img/named_deep_bass.png)

  | Slot 1: traditional | Slot 2: classic synth | Slot 3: weird and wonderful |
  | --- | --- | --- |
  | GRAND PIANO, ELECTRIC PIANO, CHURCH ORGAN, JAZZ ORGAN, NYLON GUITAR, ACOUSTIC GUITAR, CONCERT HARP, FLUTE, CLARINET, OBOE, TRUMPET, FRENCH HORN, BRASS SECTION, STRING ENSEMBLE, SOLO CELLO, PIZZICATO, CHOIR AAHS, MUSIC BOX, VIBRAPHONE, MARIMBA, CELESTA, HARPSICHORD, ACCORDION, HARMONICA, FINGER BASS, UPRIGHT BASS, PAN FLUTE, TENOR SAX, KALIMBA, TUBULAR BELLS, STEEL DRUMS, SITAR | HOOVER BASS, TRANCE SUPERSAW, ACID BASS, REESE BASS, WOBBLE BASS, FAT LADDER BASS, SYNC LEAD, PWM PAD, POLY BRASS, CHIPTUNE ARP, STRING MACHINE, FM BELL, BELL ARP, FM BASS, SYNTH PLUCK, GATED PAD, HOUSE ORGAN, RAVE STAB, SUB BASS, DEEP BASS, LASER ZAP, PORTAMENTO LEAD, JUMP BRASS, SWEEP PAD, TAPE FLUTE, BERLIN SEQUENCE, SPACE ARP, SYN TOM, SINE WHISTLE, UNISON LEAD, ACID SEQUENCE, FUNK CLAV | MANDELBROT CHOIR, JULIA DRIFT, BURNING SHIP, STRANGE ORBIT, CHAOS ENGINE, CANTOR STAIRCASE, RING MOD ROBOT, METAL RAIN, GLASS INSECTS, BROKEN RADIO, BITCRUSH GLITCH, TIDAL PAD, WARP DRIVE, FEEDBACK LOOP, FRACTAL SEQUENCE, WHALE SONG, ALIEN TALK, BOWED METAL, BLANCMANGE, WEIERSTRASS WIND, ROSSLER BELLS, GRANULAR DUST, DRUNK ARP, SPECTRAL SHIMMER, GRAVITY WELL, CLOCKWORK, DEEP SPACE, MUTANT BASS, BEE SWARM, HAUNTED MUSICBOX, FRACTAL STORM, INFINITE ZOOM |

  The ones named ARP have the arpeggiator on (hold a chord), and so do METAL RAIN, GLASS INSECTS and GRANULAR DUST,
  whose grains are arpeggios; the ones named SEQUENCE, and CLOCKWORK, have the sequencer on (press PLAY). Slot 3's
  have four to nine matrix rows each, from all three LFOs, ENV2, ENV3, RAND, KEY, PRESS (aftertouch) and the mod
  wheel, so try them with the wheel and pressing harder. Slot 4's are the 16 kits' patterns (twice) with drawn
  sounds. Save over any of them. Every sound of slots 1–3 has **VEL → AMP** on matrix row 1 (+50 % unless the
  sound wants less), so it plays louder the harder you press.
* **SAVE** opens the SAVE page: K1 the preset to write, K2 the cursor, K3 the letter, K4 space/delete (16 letters).
  SAVE there writes and goes back to HOME; any other button leaves. A **long SAVE** saves over the slot's own preset at once.
* **SysEx out**: on the SAVE page turn K1 past preset 32 to **SX SND** (this sound, under the name on the page),
  **SX SLOT** (the slot's 32 presets) or **SX ALL** (all 128, one after another), then press SAVE. They go over USB as
  SysEx to whatever is listening (the web editor, a DAW, a SysEx librarian); a bar shows the progress. With no
  computer reading it says NO COMPUTER.
* **SysEx in**: send a dump back and FractalScope takes it: a single sound saved as SX SND lands in the slot as an edit
  (SAVE lit, nothing stored until you save); presets from SX SLOT or SX ALL go back into their own places, stored.
  A preset only goes into its own kind of slot (a DRUMS one into slot 4).
* **RANDOMIZE** (a long SEL on a SEL, HOME2, HOME3 or EDIT page) draws a new sound for the edited slot, leaving its ARP, SEQ and
  recorded steps alone. A second long SEL within 3 s undoes it. It draws as strangely as the preset's place: on
  presets 1–8 a row or two of modulation, then more rows from random sources to random destinations, deeper as the
  number grows, and from 17 on oscillators acting on each other (RING, PM, FEED); 25–32 wild.
* **New sounds, same names**: ENV + GLO, then PLAY. Every preset of every slot gets a new random sound under the
  name it had, **your saved ones too** (back them up first). Their ARP and SEQ are drawn too, always with **4, 8, 16
  or 32 steps**, never a number between.
* **Factory presets back**: hold SAVE while powering on, then press SAVE. Slots 1–3 get the named sounds again (with
  newly drawn sequences) and the drums new drawn sounds, **your saved ones too**.
* **Backup**: SX ALL (or the librarian's Save library) keeps every preset in one .syx file; every preset and setting
  to a file and back over USB with fm1-base's `tools/fm1_backup.py`.

## Web editor and librarian

FractalScope has an editor and librarian that runs in **Chrome or Edge** (they have Web MIDI with SysEx). It is one
file, [`web/fractalscope-editor.html`](web/fractalscope-editor.html): download it and double-click it, or put it on any
web host. Press **Connect FM-1** and allow MIDI with SysEx. It finds the FM-1's port by name
(pick another in the list if it doesn't).

* **Editor**: every value of a slot's sound on one page, in cards named after the FM-1's pages, with the FM-1's own
  words and units: no paging through menus. The windows have FUNCTION, ZOOM, X, Y, DETAIL, MORPH, MORPH2 and EDGE
  (named as each function names them; type a value for fine moves when zoomed deep), ETCHSKETCH is drawn with the
  mouse, and the oscillators' tuning, the 16 matrix rows, the 32 steps and the drums' 8 × 32 grid and per-drum values
  are tables. Cards marked EVERY SLOT are the globals. With **live** on, each change is heard as you make it; with
  **follow** on, the page reads the slot back every 1.5 s, so knobs turned on the FM-1 show too. **Get sound**,
  **Send sound**, **Store** with **INTO n** (the preset on the FM-1 to store into), and **Save .syx** / **Open .syx**
  for a single sound.
* **Picking presets**: the **SLOT** buttons pick the slot to edit and **PRESET** lists its 32 presets by name;
  picking one sends a Program Change (GLO5 PROGRAM on 128 or SLOT) and the FM-1 loads it. It works the other way too:
  turn PRESET (or ALGO) on the FM-1 and the editor follows, as it does a Program Change from anywhere else.
* **Randomize** draws a new sound for the slot on the FM-1 (as a long SEL) and **Undo** takes it back within 3 s.
* **Playing from the computer**: a bar along the bottom of the page has **PLAY** (the slot's sequence: it turns into
  **STOP** while that runs), **PLAY ALL** (every slot's sequence from step 1 together, as GLO + PLAY), **STOP ALL**, **LATCH** and **KEY
  LOCK** (lit when on, as on the FM-1), **OCT − / OCT +** and **VEL**, over a three-octave keyboard to click or drag
  along. The computer keyboard plays too: Z S X D C V G B H N J M is the lower octave, Q 2 W 3 E R 5 T 6 Y 7 U I 9 O
  0 P the upper. On slot 4 the keyboard becomes **eight drum pads** (KICK .. FRACTAL).
* **Librarian**: all 128 names; **Get all from FM-1** reads every preset; drag presets to swap them (within the same
  kind of slot), save the library as one .syx file or open one, send back the changed presets (**Send changed**) or
  all of them (**Send all**), or open one in the editor (double-click or **Edit selected**). Keep a library file of
  your own sounds before a firmware update that remakes the factory presets.

| | | |
| --- | --- | --- |
| ![](docs/img/web_editor.png) | ![](docs/img/web_drums.png) | ![](docs/img/web_library.png) |
| BELL ARP in the editor, with the transport and keyboard | A DRUMS kit, with the pads | The librarian (from the host harness, which keeps preset 17 INIT) |

![](docs/img/save_sysex.png)

The protocol (manufacturer ID 7D, then "FR") is in [docs/PLAN-V2.md](docs/PLAN-V2.md) Appendix P, for anyone who
wants to write their own tools.

## Reference numbers

| What | Number |
| --- | --- |
| Firmware file | `fractalscope.fwsc` (built at `app/build/fractalscope.fwsc`) |
| Package identity (M-Flasher, the updater) | `FM-1_83000` for a development build; releases `FM-1_830XXYYZZ` (version XX.YY.ZZ). Set in `app/fm1.toml` (`id_prefix = "FM-1_830"`); a fork should choose its own |
| USB device | manufacturer `fractalscope-fm1`, product `FRACTALSCOPE FM-1` (USB MIDI, and USB audio as fm1-base provides) |
| Version | `APP_VERSION_STR` in `app/app.h` (3.1); backup format 4 (`APP_BACKUP_VERSION`; v3 restores no older format; a v3.0 backup's presets convert) |
| MIDI in, default channels | slot 1: 1, slot 2: 2, slot 3: 3, DRUMS: 10; other channels: the edited slot (GLO4 MIDI changes them) |
| MIDI out (USB) | each slot's notes on its GLO4 channel (or 1, 2, 3, 10 if that is OFF) |
| Messages received | note on/off, pitch bend (±2 semitones), channel pressure, CC 120 and 123 (all notes off); with GLO5: the CCs above, Program Change, clock, Start, Stop, Continue, Song Position |
| Messages sent (GLO5) | clock and Start/Stop (CLOCK SEND), the mapped CCs and Program Change (CC IN + OUT), all over USB |
| Drum notes (General MIDI) | KICK 36, SNARE 38, CLAP 39, C-HAT 42, O-HAT 46, TOM 45, PERC 37, FRACTAL 76 |
| Keys | 27 keys; the lowest is F3 (MIDI note 53) at OCTAVE 0 |
| Presets | 32 per slot, in 8 store objects per slot of 4 presets (objects 2–33; object 0 the settings, 1 the platform's panel, 34–35 the sequence library) |
| Parameter IDs | every value's stable ID, range and default: [docs/PARAMS.md](docs/PARAMS.md) (the matrix's destinations and the backup use them) |

The pages in SELECT's order: HOME1, HOME2, HOME3, HOME4 MACROS, SAVE, ARP, ARP SETTINGS, ARP STRUM, SEQ, SEQ SETTINGS, SEQ SONG, SEQ ALL SONGS, SEQ COPY TO LIBRARY, REC, FX CHAIN, FX1–FX4,
OSC1 FUNCTION … OSC3 SETTINGS, ENV1–ENV3, LFO1, LFO1 SETTINGS, LFO2, LFO2 SETTINGS, LFO3, LFO3 SETTINGS, MATRIX, GLO1–GLO6 (41; DRUMS
skips the ones it doesn't have, and an empty FX place is passed over).

## Troubleshooting

* **PAN does nothing, or centred sounds are quiet on headphones:** check the plug. On the owner's FM-1 a plug pushed
  fully in made everything mono (the classic sign of a lost ground: the two earpieces then hear left minus right, so
  anything centred cancels); pulled out a little, it was proper stereo. Try another cable or headphones with a plain
  3-pole (TRS) plug.
* **Clicks or cut-off notes:** look at GLO3. XRUNS are blocks that came late, SHED voices dropped to catch up. Fewer
  oscillators per voice (LEVEL 0 costs nothing), fewer held notes, or a slot left silent bring the load down.
* **A sound you liked is gone after RANDOMIZE:** a second long SEL within 3 seconds undoes it.
* **The intro every start is too long:** press any button or key to skip it. (Turning a knob keeps it on screen.)
* **Two failed starts in a row** drop the FM-1 into its update mode; install the firmware again.

## Build, test, install

### Host harness (no hardware, no JieLi toolchain)

Needs a C compiler and Python 3 with Pillow (and numpy for the audio checks). It also needs an fm1-base checkout for
the UI fonts.

    git clone --recursive https://github.com/charlesvestal/fm1-base base
    FM1_BASE=base host/run.sh

This builds `build/host/sim` from the real `app/app.c` and `app/dsp/*.c` and runs `host/tests/*.txt`. It writes
screenshots (PNG) and recordings (WAV) to `build/host/`, then checks them: pitch and aliasing (`audio_check.py`), the
effects and the matrix (`fx_check.py`), the STRING and CHAOS functions (`string_check.py`, `chaos_check.py`), the drums
(`drum_check.py`), the four slots' levels (`level_check.py`), and DIST, COMP, the speaker modes and a delay's tail
(`extras_check.py`). [docs/DEVELOPING.md](docs/DEVELOPING.md) explains the code, its rules and how to change it.

### Firmware for the FM-1

FractalScope is an [fm1-base](https://github.com/charlesvestal/fm1-base) app (on
[felucca-bsp](https://github.com/hugelton/felucca-bsp)). JieLi's toolchain is a Linux x86-64 program only. On Linux
x86-64 it runs natively. On a Mac, fm1-base runs it for you inside a linux/amd64 container.

**Linux x86-64 or an Apple-silicon Mac (M1 or later):**

    git clone --recursive https://github.com/charlesvestal/fm1-base base
    base/tools/setup_toolchain.sh               # toolchain + the AC79 SDK's files, pinned and hash-checked, into base/.toolchain
    ./build.sh                                  # -> app/build/fractalscope.fwsc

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

See [Installing](#installing). The image keeps fm1-base's update entry, so you can replace it over USB like any
firmware.

## Source layout

| Path | What |
| --- | --- |
| `app/app.c`, `app/app.h` | The app's entry: `app.c` includes the registry, the presets and then **its parts in order** (a unity build: each part sees the ones before it): `slots.c` (slots, windows, MUTE/SOLO), `settings.c` (object 0), `banks.c` (banks, factory set), `sequences.c` (stored sequences, drums' steps, FX CHAIN, `slot_apply`), `jobs.c` (fractal jobs), `ui.c` (pages, controls, footer text), `input.c` (turns, page changes, SAVE, RANDOMIZE), `song.c`, `library.c`, `midi.c`, `sysex.c` (SysEx, then `input()` and the lights), `draw.c`, `contract.c` (fm1-base's `app_init`, `app_render`), `intro.c`, `saver.c`, `frame.c` (the main loop), `host.c` (the harness's checks) |
| `app/params.[ch]` | The parameter registry: every value by stable ID, its range, format and modulation |
| `app/presets.[ch]` | The stored preset, banks, INIT, the random draw and its names |
| `app/factory.c` | Slots 1–3's 96 named factory sounds, each a recipe of changes from INIT |
| `app/dsp/fractal.[ch]` | The functions (fractals, shapes, ETCHSKETCH, the STRING and CHAOS pictures) and the window model |
| `app/dsp/synth.[ch]` | Voices with three oscillators (tables, strings, the Rössler attractor) and the drums, mip-mapped tables, envelopes, filters, LFOs, clock, ARP/SEQ, the drums' sequencer, matrix, chorus, delay |
| `app/dsp/music.[ch]` | Scales, quantising, the arpeggiator's orders, the sequencer's degrees and gates |
| `app/dsp/fmath.h` | Freestanding float math (no libm on the device) |
| `app/fm1.toml`, `app/words.tsv` | fm1-base build settings; the screen reader's words |
| `host/` | The host harness: `sim.c` (platform stubs and a screen), tests, the audio checks |
| `web/editor/` | The web editor and librarian (Web MIDI, SysEx); `fractal_data.js` is written by the harness from the firmware's tables |
| `web/fractalscope-editor.html` | The same editor as one page, made from `web/editor/` by `python3 host/bundle_editor.py` |
| `docs/DEVELOPING.md` | For anyone (human or AI) changing or building the code: the rules, the structure, recipes |
| `docs/PARAMS.md` | Every parameter's stable ID, range and default |
| `docs/PLAN-V2.md` | v2's specification, the changes appendix by appendix, decisions, budgets, phases and build log |
| `PLAN.md` | v1's research: the hardware, other FM-1 firmware projects, the fractal maths |

Device notes: all DSP is float or 32-bit integer. The pi32v2 core corrupts registers when inlined 64-bit multiplies
sit next to 16-bit loads (felucca-bsp `docs/CPU.md`), so there are none. Large buffers (tables, delay lines, the
canvas) live in the RAM pool. The render's inner loops (the table oscillator, STRING, CHAOS, the drums, the slot's
effects) run from RAM, out of the way of the flash cache's misses. `app_overload` sheds a voice if the render ever
runs late.

Before a public release, set your own `id_prefix` (package identity) in `app/fm1.toml`.

## Credits and licence

FractalScope is MPL-2.0 (see `LICENSE`). It builds on fm1-base (Charles Vestal, MPL-2.0) and felucca-bsp (Leo Kuroshita /
Hügelton Instruments, MPL-2.0), and it uses ideas from Felucca, fm1-ctl and M-VAVE's fm1_open. M-VAVE and FM-1 are
trademarks of their owners. This project is not affiliated with M-VAVE.
