# FractalScope

**Fractal synthesis for the M-VAVE FM-1.** Four instruments play at once, one per slot. Each oscillator's waveform is
a window onto a fractal: zoom in, pan, and the sound follows.

| ![](docs/img/home_scope.png) | ![](docs/img/osc_weierstrass.png) | ![](docs/img/intro_julia.png) | ![](docs/img/drums_seq_drum.png) |
| :-: | :-: | :-: | :-: |
| HOME: the oscilloscope | A fractal window is the wave | The intro: fly the zoom | DRUMS: fractal rhythms |

## The four slots

**ALGO** picks the slot you edit and play. The others keep playing.

| Slot | What it is |
| --- | --- |
| **1–3: synths** | 8 voices, **three oscillators** each. An oscillator plays a **fractal** (Weierstrass, Takagi, Cantor, Riemann, fractal noise, Mandelbrot, Julia, Burning Ship), a **basic shape**, **ETCHSKETCH** (a wave you draw), **STRING** (a plucked string) or **CHAOS** (a strange attractor played in tune). OSC2 and OSC3 can mix with, ring-modulate, phase-modulate or feed the oscillator before them. Each slot also has 3 envelopes, 3 LFOs, a 16-row modulation matrix, and an arpeggiator and sequencer that keep every note in key. Slot 1's presets are traditional instruments, slot 2's classic synths, slot 3's strange sounds. |
| **4: DRUMS** | 8 synthesized drums and an 8-track sequencer. Each track is programmed by hand, spread evenly (Euclidean) or drawn from a fractal. The black keys play the drums; the white keys turn the picked drum's steps on and off. |

Every slot has **32 presets**, an **FX chain** (filter, distortion, compressor, chorus, delay, reverb) and a **song**
(a list of presets and sequences played in turn).

| ![](docs/img/string_page.png) | ![](docs/img/chaos_page.png) | ![](docs/img/v3_fxchain.png) | ![](docs/img/lfo_chaos.png) |
| :-: | :-: | :-: | :-: |
| STRING | CHAOS | FX CHAIN | A chaos LFO |

## Install

1. **Back up first.** FractalScope can't read other firmwares' projects, patches or samples, and they can't read
   its data.
2. Download `fractalscope-3.1.fwsc` from [Releases](https://github.com/bitmat1/FractalScope/releases).
3. Install it with **M-Flasher** or from [The Firmware Hub](https://thefirmwarehub.com/firmware/fractalscope/).

**[Try FractalScope in your browser](https://jakehandy.github.io/fm1-browser-simulator/?fw=https://raw.githubusercontent.com/bitmat1/FractalScope/main/docs/fractalscope.rfm1)**,
no FM-1 needed: the link opens [`docs/fractalscope.rfm1`](docs/fractalscope.rfm1) in the FM-1 Browser Simulator.
Download that file to run it in another `.rfm1` host (RemoteFM1 for iOS, FM1VST), or build your own with
`./build.sh --rfm1`. It is the same code, run as WebAssembly: screen, sound, keys, knobs and presets.

The first start makes the factory presets (a few seconds), then plays the intro. Press any button or key to skip it,
or turn a knob to fly the zoom yourself.

To go back to the stock firmware, install the official V15 from M-VAVE's workbench or Felucca's installer. You
install custom firmware at your own risk.

## The controls

**K1–K4** always edit the four values shown in the footer. **SELECT** steps through every page. Each button opens
its group of pages, and pressing it again moves to the next page in the group.

| Button | Its pages | Hold it |
| --- | --- | --- |
| **HOME** | HOME1 main · HOME2 levels · HOME3 tuning · HOME4 macros | With keys held: LATCH them. With none: stop everything |
| **SEL** | The oscillators: OSC1–OSC3, FUNCTION and SETTINGS (DRUMS: the kit) | RANDOMIZE the sound (hold again within 3 s: undo) |
| **ENV** | ENV1 (amp) · ENV2 · ENV3 | — |
| **LFO** | LFO1–LFO3, each a window and its settings | — |
| **EDIT** | The modulation matrix | Matrix on/off |
| **FX** | FX CHAIN · FX1–FX4, the effects in order | That effect on/off |
| **ARP** | The ARP window · settings · strum | ARP on/off |
| **SEQ** | The SEQ window · settings · song · all songs · copy to library | On the song pages: the song on/off. DRUMS: a new drum pattern |
| **REC** | Arms recording | Clear the sequence |
| **SAVE** | Name the preset and pick its place | Quick save over the slot's own preset |
| **GLO** | Scale and tempo · slot levels · colours and speaker · MIDI · sync · scope | Scale and KEY LOCK on/off |
| **PLAY** | Starts and stops the slot's sequence | Restart every playing sequence from step 1 together |

| Other controls | What they do |
| --- | --- |
| **ALGO** | Picks the slot you edit and play (1–4) |
| **PRESET** | Picks the slot's preset (it loads when you stop turning) |
| **OCT− / OCT+** | Move the slot's octave |
| A slot's level, **flicked quickly** (HOME2 K4, GLO2 K1–K4) | Clockwise: SOLO the slot. Anticlockwise: MUTE it. Again: off |

| Press | What it does |
| --- | --- |
| **GLO** held + **PLAY** | Start every slot's sequence together |
| **OCT−** + **OCT+** | Screensaver (PLAY turns its sound on and off, anything else ends it) |
| **ENV** + **GLO**, then **PLAY** | New random sounds for every preset, names kept (**your saved ones too**) |
| Hold **SAVE** while powering on, then **SAVE** | Factory presets back (**your saved ones too**) |
| Tap **SEQ** on GLO1 or GLO5 | Tap tempo |

| ![](docs/img/matrix_16.png) | ![](docs/img/song_playing.png) | ![](docs/img/v3_macros.png) | ![](docs/img/glo2_meters.png) |
| :-: | :-: | :-: | :-: |
| The matrix | A song | Macros | Slot meters |

## MIDI and the web editor

- **MIDI** over USB and the TRS jack. Channels 1, 2 and 3 play slots 1–3, and channel 10 plays the drums (change them
  on GLO4). Clock, CCs and Program Change are set on GLO5.
- **Web editor and librarian:** open [`web/fractalscope-editor.html`](web/fractalscope-editor.html) in Chrome or
  Edge. It shows every value of a sound on one page, plays the FM-1 from the computer, and saves and restores all 128
  presets as one `.syx` file.

![](docs/img/web_editor.png)

## More

- **[The manual](docs/MANUAL.md):** every page, knob and feature in detail, the MIDI numbers, and troubleshooting.
- **[Developing](docs/DEVELOPING.md):** building the firmware, running the tests, and how the code is put together.

## Credits and licence

FractalScope is MPL-2.0 (see `LICENSE`). It builds on [fm1-base](https://github.com/charlesvestal/fm1-base) (Charles
Vestal) and [felucca-bsp](https://github.com/hugelton/felucca-bsp) (Leo Kuroshita / Hügelton Instruments), both
MPL-2.0, and uses ideas from Felucca, fm1-ctl and M-VAVE's fm1_open. M-VAVE and FM-1 are trademarks of their owners.
This project is not affiliated with M-VAVE.
