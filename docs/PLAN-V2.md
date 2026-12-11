# FractalScope (FRACTAL) v2: plan and specification

*(Written while the firmware was called FRACTAL; it is FractalScope now. FRACTAL below is that name, or the engine of slots 1-3, which keeps it.)*

Status: **phases 5 and 6, the owner's third request (Appendix D: OSC2, basic shapes, ARP modes, clearer screens) and
fourth request (Appendix E: REC arm and clear, SUSTAIN steps, the SEQ FUNCTION RECORD) built, waiting for the owner's
FM-1 report**; then phase 7, **re-planned by Appendix E as four different engines** (section 8: FRACTAL, STRING,
CHAOS, DRUMS; P7a, the four-slot framework with silent stubs, built) (phases 0–4 done and tried on the owner's FM-1; the X-sweep fix after phase 4 waits for the owner's ear
too) (written 2026-12-05; amended 2026-12-05 with Appendix B: finer waveform editing, and
smooth modulation of every waveform value, X and Y included; amended again with Appendix C: a randomize function on the
EDIT pages, and a text colour of its own for each of the four slots). v1 (the code in `app/` today) builds, has been installed on an
FM-1 with M-Flasher, and works. This document is everything a future developer (human or AI) needs to build v2. It
contains:

- what changes from v1 (Appendix A lists it)
- the decisions made where the request left room
- the architecture changes
- memory and CPU budgets
- the work in phases, with a checklist
- how each phase is tested

**Read `CLAUDE.md` first** for the project's constraints (no 64-bit multiplies, no libm, what may run in the audio
interrupt, and so on). Where this plan says "proposed", it is a default chosen for the owner. Open questions (section
12) list them. If the owner is reachable, ask. Otherwise build the default and say so.

---

## 1. Summary of the changes

| # | Change | Section |
| --- | --- | --- |
| 1 | The SELECT encoder only moves through the control pages, forward or back, in a fixed ring. The page buttons jump into the ring. | 3 |
| 2 | K1–K4 always edit the four values in the current page's footer | 3 |
| 3 | 64 presets that hold every control value. PRESET loads one. 1–32 have pun names and are randomised on first run. 33–64 are all "INIT". | 5 |
| 4 | A long press turns a button's function on or off (ARP, FX, LFO, GLO scale, ...) | 4 |
| 5 | FX1 = filter (cutoff, resonance, drive, type). FX2 = delay (time, repeat, mix, sync). FX3 = chorus/flanger. | 6.1–6.3 |
| 6 | SEL = a modulation matrix (8 rows: source → destination × depth). Every control value is a destination. | 7 |
| 7 | ENV1 (amp) plus a new ENV2 for the matrix | 6.4 |
| 8 | Two LFOs, each with a wave page and a settings page (rate, sync, retrigger, phase). Depth and destination move to the matrix. | 6.5 |
| 9 | EDIT1 = zoom, X, Y, detail. EDIT2 = morph, MORPH2 (new), edge, function. | 6.6 |
| 10 | GLO1 = scale (40 scales), root, tempo, latch. GLO2 = swing, voices, key lock, theme. | 6.7 |
| 11 | HOME shows the preset number and name and an oscilloscope of the audio output | 6.8 |
| 12 | ALGO chooses which of **4 running slots** is being edited. Each slot runs its own preset at the same time. Since Appendix E each slot is **a different engine**: FRACTAL, STRING (Karplus–Strong), CHAOS (strange attractors), DRUMS. | 8 |
| 13 | SAVE opens a page to choose the slot number, edit the name, then write | 5.4 |
| 14 | ARP plays only the pressed notes. They are spread across the window's height, and the curve picks the nearest. | 6.9 |
| 15 | REC records the sequence: notes, rests and SUSTAIN steps; the SEQ's FUNCTION RECORD plays it (Appendix E) | 6.10 |
| 16 | Every page's header shows the preset name, with `*` when it has been edited | 3.3 |
| 17 | **Finer waveform editing**: a slow turn of any waveform knob changes the waveform smoothly instead of jumping | 6.11 |
| 18 | **Every waveform value of every window can be modulated, X and Y included**, and X/Y modulation sounds smooth | 7.4, 6.11 |
| 19 | **RANDOMIZE** on the EDIT pages: new random control values for the edited slot | 6.12 |
| 20 | **Each of the four slots (ALGO) has its own text colour**, different from the other three | 8.8 |

---

## 2. Where v1 stands (what changes)

| v1 (today) | File | v2 |
| --- | --- | --- |
| Pages `PG_OSC, LFO, ARP, SEQ, *_SET, ENV, FX, GLO`. The `PG[]` table gives each page 7 controls (K1–K4 + SELECT/ALGO/PRESET). | `app/app.c` ~line 255 | 21 pages in a ring, 4 controls each. SELECT, ALGO and PRESET become global. |
| Parameters: `enum P_*`, with `PD[]` descriptors (`pdesc_t`) | `app/app.c` ~line 15–70 | A parameter **registry** with stable IDs, modulation class, random range and page (section 9.1) |
| One settings object `fz_settings_t` ("FRC1") with params + 4 views | `app/app.c` ~line 75 | 64 presets in 16 bank objects, plus a global settings object "FRC2" (section 5) |
| SEL held = fine steps (`input()`, `fine`) | `app/app.c` ~line 676 | Encoder acceleration (section 4.3). SEL = matrix page. |
| One LFO, `P_LDEPTH`/`P_LDEST` (PITCH/FILTER/AMP/WARP) | `synth.c`, `app.c` | 2 LFOs per slot. Routing only through the matrix. |
| ARP pool = held notes × OCTAVES, banded by value (`mus_arp_index`) | `music.c:88`, `synth.c:~180` | Pressed notes only, drawn as lines, nearest note (section 6.9) |
| SEQ is generated only | `mus_seq_build` | Generated, or the recorded steps (FUNCTION RECORD, section 6.10) |
| One synth: `syn_par`, `syn_pat`, `syn_st` globals, 8 voices, one delay `fz_delay[16384]` (float, pool) | `synth.[ch]`, `app.c:1073` | 4 slots, each a different engine with its own voices (section 8), a delay per slot as int16 at 22.05 kHz (section 10) |
| REC toggles the ARP | `button()` | REC arms recording (a press; again: off) and opens the REC page; a long press clears the steps to rests. ARP's on/off moves to a long press of ARP. |
| HOME = the oscillator's fractal page | | HOME = preset and oscilloscope. The oscillator window is on the EDIT pages. |
| Window steps per detent: ZOOM ¼ octave (×2 coarse), X 1/32 window (1/256 fine), Y 1/16 height, MORPH 1 of 100, DETAIL 1 of 10 (`turn()`, `app.c` ~line 560; `fr_view_t`) | `app.c`, `fractal.h` | 4–16× finer (section 6.11), a new 20-byte `fr_view_t` |

---

## 3. Navigation

> **Appendix H (2026-12-08) changed sections 3, 4, 6.7 and 7's layout**: 34 pages; SEL has the oscillators' pages,
> EDIT the mix, the tuning and the matrix; ARP KEYS (LATCH, KEY LOCK), FX4 DIST, FX5 COMP, GLO2 SLOTS and GLO3 are
> new; SEQ has no long press (PLAY starts the edited slot's sequence); VOICES is gone. See H.3 for the ring as built.

### 3.1 The page ring (SELECT encoder)

The SELECT encoder moves one page per detent and wraps at both ends. It does nothing else. The order follows the
owner's list, plus ARP SET and SEQ SET (see question Q1):

| # | Page | Button (short press) | K1 | K2 | K3 | K4 |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | HOME | HOME | LEVEL | PAN | OCTAVE | GLIDE (*proposed*, Q2) |
| 2 | SAVE | SAVE | SLOT | CURSOR | LETTER | SPACE/DEL |
| 3 | ARP (window) | ARP | ZOOM | X | Y | FUNCTION |
| 4 | ARP SET | ARP again | RATE | GATE | STEPS | TRIGGER (STEP/CHANGE) |
| 5 | SEQ (window) | SEQ | ZOOM | X | Y | FUNCTION |
| 6 | SEQ SET | SEQ again | STEPS | RATE | RANGE | DENSITY |
| 7 | REC | REC | STEP | NOTE | GATE | KEYS (TRANSPOSE/PLAY) |
| 8 | FX1 FILTER | FX | CUTOFF | RESO | DRIVE | TYPE |
| 9 | FX2 DELAY | FX again | TIME | REPEAT | MIX | SYNC |
| 10 | FX3 CHORUS | FX again | TYPE (CHORUS/FLANGER) | RATE | DEPTH | MIX |
| 11 | MATRIX | SEL | ROW | SOURCE | DEST | DEPTH |
| 12 | ENV1 AMP | ENV | ATTACK | DECAY | SUSTAIN | RELEASE |
| 13 | ENV2 MOD | ENV again | ATTACK | DECAY | SUSTAIN | RELEASE |
| 14 | LFO1 (window) | LFO | ZOOM | X | Y | FUNCTION |
| 15 | LFO1 SET | LFO again | RATE | SYNC | RETRIG | PHASE |
| 16 | LFO2 (window) | LFO again | ZOOM | X | Y | FUNCTION |
| 17 | LFO2 SET | LFO again | RATE | SYNC | RETRIG | PHASE |
| 18 | EDIT1 | EDIT | ZOOM | X | Y | DETAIL |
| 19 | EDIT2 | EDIT again | MORPH | MORPH2 | EDGE | FUNCTION |
| 20 | GLO1 | GLO | SCALE | ROOT | TEMPO | LATCH |
| 21 | GLO2 | GLO again | SWING | VOICES | KEY LOCK | THEME |

- A button press goes to its group's first page. Pressing it again while in the group moves to the group's next page
  and wraps (FX: 8→9→10→8; LFO: 14→15→16→17→14).
- PLAY, OCT- and OCT+ are not pages. PLAY starts and stops the transport. OCT± changes the edited slot's OCTAVE (the
  HOME K3 value).
- **EDIT follows context** (*proposed*, Q8). Pressing EDIT while on a window page (ARP, SEQ, LFO1, LFO2) opens
  EDIT1/EDIT2 for *that* window. The header says which, for example "EDIT · LFO1". Reached any other way (the ring,
  or EDIT from a non-window page), EDIT edits the oscillator. This is how the LFO, ARP and SEQ windows get MORPH,
  MORPH2, DETAIL and EDGE without more pages.
- Implementation: replace `PG[]` with a `page_t` table `{title, sub, group, view, ctl[4]}`, where `ctl` is a
  registry ID or a special control (window field, matrix cell, save-page control). `fu.page` becomes an index into the
  ring. The `ENC_SLOT` map in `input()` goes away: K1–K4 → `ctl[0..3]`, SELECT → ring, ALGO → edited slot, PRESET →
  preset in the edited slot.

### 3.2 The four knobs

K1–K4 always edit the four footer cells, left to right. A cell whose value is modulated (section 7) draws a small
bar for the modulation's current offset. Turning a knob shows the value large in the header's second row for 1.5 s,
as v1 does.

### 3.3 The header (every page)

```
 2·07 JULIA JAMS*                 C MAJ 120 ▶
 EDIT · LFO1          (or the last value turned, or a message)
```

- `2` = the edited slot (ALGO), `07` = its preset number, then the name, then `*` when the slot's working copy differs
  from the stored preset.
- On the right: the root and scale (dimmed when the scale is off), the tempo, ▶ while the transport runs, and the four
  slots' activity as 4 small dots (lit while a slot sounds).
- `*` comes from a `dirty` flag per slot, set by every edit and cleared by loading or saving. Don't compare bytes.

---

## 4. Buttons and encoders

### 4.1 Short press and long press

A **long press** is a button held for ≥ 500 ms (`LONG_MS`). It fires **once, when the threshold is reached**, so the
LED changes while the finger is still down. A press released earlier is a **short press**, acted on at **release**.
PLAY, OCT- and OCT+ have no long press and act on press, as now. Track `down_at[b]` and `long_done[b]` per button in
`input()`, using `plat_buttons()` and `plat_ms()`.

| Button | Short | Long (on/off) |
| --- | --- | --- |
| HOME | HOME page | all notes off in every slot, and stop the transport (*proposed*) |
| SAVE | SAVE page. On the SAVE page: write. | quick save over the slot's own preset number (*proposed*) |
| ARP | ARP / ARP SET | **ARP on/off** for the edited slot |
| SEQ | SEQ / SEQ SET | **SEQ on/off** for the edited slot (it plays while the transport runs) |
| REC | REC page. On the REC page: clear all recorded steps (press twice: "PRESS AGAIN TO CLEAR"). | **Record arm** on/off |
| FX | FX1 → FX2 → FX3 | **the effect on the current FX page** on/off (filter bypass, delay, chorus). Away from the FX pages: all three. |
| SEL | MATRIX | **matrix on/off** (every row bypassed) |
| ENV | ENV1 / ENV2 | **ENV2 on/off** (off: it outputs 0) |
| LFO | LFO1 / SET / LFO2 / SET | **the LFO of the current page** on/off. Away from the LFO pages: LFO1. |
| EDIT | EDIT1 / EDIT2 | on EDIT1/EDIT2: **RANDOMIZE** the edited slot (section 6.12). Elsewhere: none. |
| GLO | GLO1 / GLO2 | **scale on/off**. Off: the scale acts as CHROMATIC for the SEQ, KEY LOCK and the scale display. |
| PLAY | transport start/stop | none |
| OCT-/+ | octave | none |

Every on/off state is a preset value (stored in the registry like any other: `P_ARP_ON`, `P_SEQ_ON`, `P_FLT_ON`,
`P_DLY_ON`, `P_CHO_ON`, `P_MTX_ON`, `P_ENV2_ON`, `P_LFO1_ON`, `P_LFO2_ON`, `P_SCALE_ON`), except record arm, which
is not stored.

### 4.2 LEDs (`plat_lights`)

- **Lit:** the current page's button, PLAY while the transport runs (red while record is armed), and SAVE while the
  edited slot is dirty.
- **Dim:** buttons whose function is on in the edited slot (ARP, SEQ, FX if any effect is on, SEL, LFO if either is
  on, GLO if the scale is on, ENV if ENV2 is on).
- **Keys:** lit for notes sounding in the edited slot. Use `plat_lights_mid` for notes of the other slots
  (*proposed*).

### 4.3 Fine control without SEL

SEL is now the matrix page, so "hold SEL for fine steps" goes. Instead, **encoder acceleration**: a detent less than
30 ms after the previous one counts ×16, less than 70 ms ×4, otherwise ×1. A slow turn therefore moves by the
finest step, and a fast spin still crosses the whole range in a turn or two. Each registry entry keeps a `coarse`
field that caps the fast multiplier (lists and on/off values never accelerate). The waveform values' finest steps are
in section 6.11.

### 4.4 ALGO and PRESET

- **ALGO** selects the edited slot, 1–4, and wraps. The header and every page follow at once. Keys play the edited
  slot from the next press. A held key releases on the slot that started it (store the slot with `key_note[k]`).
- **PRESET** steps the edited slot's preset number 1–64 and wraps. It loads after **300 ms without a turn**, so
  spinning past presets doesn't load each one. Meanwhile the header shows the target number and name, dimmed. If the
  slot is dirty, the first turn only shows "UNSAVED: TURN AGAIN" for 2 s, and a turn within that time goes ahead
  (*proposed*, Q12).

---

## 5. Presets and storage

### 5.1 What a preset holds

Everything on pages 1 and 3–21 except the global values (*proposed*, Q3: TEMPO, SWING and THEME are global, because
the 4 slots share one clock and one screen). A preset is a working copy in RAM per slot. Saving copies it to flash.

```c
#define PRE_NAME 18                         /* characters, uppercase A-Z 0-9 space - ! ? . ' & + */
#define PRE_MAGIC 0x31505246u               /* "FRP1" as stored (little-endian); built: app/presets.h */
typedef struct {                            /* the stored form: little-endian, packed by hand, <= 900 bytes */
    uint32_t magic;
    uint16_t version, nvals;                /* nvals: registry entries stored (a newer firmware fills the rest
                                               with defaults) */
    char name[PRE_NAME];
    int16_t val[PRE_MAXVALS];               /* by stable registry ID (section 9.1), never by enum position */
    fr_view_t view[5];                      /* OSC, LFO1, LFO2, ARP, SEQ: v2's 20-byte view (section 6.11) */
    struct { uint8_t src, dst_lo, dst_hi; int8_t depth; } mtx[8];   /* dst: registry ID */
    struct { uint8_t note, vel; } rec[32];  /* note 0 = GEN (use the fractal), 1 = REST, else MIDI note */
    uint32_t crc;
} preset_t;
```

Budget: ~200 registry values × 2 bytes + 100 (views) + 32 (matrix) + 64 (record) + name/header ≈ 600–700 bytes. **The
limit is 900 bytes**, so 4 presets fit in one store object (`PLAT_STORE_MAX` = 3840 bytes).

### 5.2 Where presets live (fm1-base store)

- **16 bank objects** `OBJ_BANK0..OBJ_BANK15`, each holding 4 presets (preset *n* is bank *n*/4, place *n*%4). Each
  object has its A/B sector pair: 16 × 8 KiB = 128 KiB at **0xBC000..0xDBFFF**. This is inside the data area
  0x97000..0xDFFFF and ends just below `OBJ_PANEL` at 0xDC000. Check that nothing else uses that range.
- **`OBJ_SETTINGS` (object 0, same number as v1)**, new layout "FRC2": tempo, swing, theme, the 4 slots' preset
  numbers, the edited slot, and a `banks_made` flag. Object numbers are stored in their records, so keep `OBJ_SETTINGS
  = 0`, `OBJ_PANEL` and add the banks after them. Never renumber.
- **Migration:** if `OBJ_SETTINGS` holds v1's "FRC1" layout, convert its params and views into the slot 1 working
  copy, marked dirty, and show "V1 SOUND IN SLOT 1: SAVE TO KEEP". Then write FRC2.
- **The name table:** keep `char names[64][PRE_NAME]` (1,152 bytes) in RAM, filled at boot by loading each bank once
  (`plat_store_load` into a 3,840-byte scratch buffer, which can be the backup buffer). PRESET browsing then needs no
  flash reads.
- **Saving rewrites one bank**: load the bank, replace one preset, save. That is one sector erase. A plain erase
  silences the sound for 8–17 ms, which would cut the other 3 slots. **Set `FM1B_ERASE_SLICED 1` in `app.h`**: about
  1 ms windows with the sound running (fm1-base `include/plat.h`, near `plat_data_erase`).
- **Backup:** set `backup = true` in `fm1.toml`, with `APP_BACKUP_OBJS` = the banks + settings, and
  `APP_BACKUP_MAGIC "FRCB"`. Users can then save all 64 presets to a file with `base/tools/fm1_backup.py`. Read
  fm1-base `device/backup.c` for the hooks (`app_backup_playing`, `_flush`, `_hold`, `_restored`).

### 5.3 First run: 32 pun presets with random values, 32 INITs

> **Appendix H**: every preset of every slot is now drawn at random (H.5); this section is the original plan.

On boot, if `banks_made` is not set (or no bank object loads):

1. Seed a small PRNG (xorshift32: 32-bit only, **no 64-bit**) from the FM-1's ID XOR `plat_ticks24()`. Every FM-1 gets
   its own set. The host harness uses a fixed seed, so tests are repeatable.
   - **Found in phase 0:** fm1-base has no `plat_uid()`. `plat_chip_uid()` (16 bytes) returns 0 unless the build has
     Wi-Fi, Bluetooth or a USB serial function (fm1-base `device/plat_fm1.c`), and `plat_dev_id()` needs the same.
     Either set fm1.toml's USB serial option (check fm1-base `tools/build.py` for its name) or seed from
     `plat_ticks24()` sampled at a human moment (the first key or button press after boot), which is random enough.
2. **Presets 1–32**: the names below, in order. Each value is drawn uniformly from its registry entry's **random
   range** (`rlo..rhi`, section 9.1), which is chosen so that a random patch is playable. For example:
   - attack 0–60
   - sustain 30–100
   - cutoff 55–127
   - resonance 0–70
   - drive 0–40
   - delay mix 0–35, chorus mix 0–40
   - LEVEL fixed at 80
   - the oscillator FUNCTION 0–7, zoom 0 to half its maximum, X any, Y ±0.5 window, DETAIL 4–8, MORPH and MORPH2 any,
     EDGE 60 % FOLD
   - ARP on in 25 %, SEQ on in 20 %, scale from {MAJOR, MINOR, DORIAN, MAJ PENT, MIN PENT, LYDIAN, HARM MINOR}, root
     any, LATCH off

   The matrix gets 2–4 rows drawn from a **curated list** of useful routings with random depth inside each one's range:
   - LFO1 → PITCH ±1–4 %
   - ENV2 → CUTOFF +20–60 %
   - LFO2 → X ±5–30 %
   - LFO1 → MORPH ±10–40 %
   - ENV2 → ZOOM ±5–20 %
   - VEL → AMP +20–50 %
   - LFO2 → PAN ±20–60 %
   - SEQ1 → CUTOFF ±10–30 %
   - ARP → Y ±10–30 %
   - RAND → MORPH2 ±10–40 %
   - KEY → CUTOFF +30 %
   - LFO1 → DLY TIME ±2–8 %

   The values come from the PRNG in one fixed order (registry order, then the matrix), so a seed always gives the same
   bank.
3. **Presets 33–64**: all named `INIT`, all identical:
   - Weierstrass with default view and detail
   - ENV1 A 0, D 64, S 100 %, R 40
   - filter LP, cutoff fully open, reso 0, drive 0
   - delay and chorus off
   - every matrix row OFF
   - ARP and SEQ off, MAJOR on C, LATCH off, LEVEL 80, PAN centre, OCTAVE 0, GLIDE 0
   - **As built (phase 2):** INIT is exactly the registry's defaults and the default windows (`pre_init`), which is
     v1's default sound, so every older host test and recording stays the same. Its ENV1 and filter values are the
     registry's (A 24, D 85, S 60 %, R 82, cutoff 100, reso 20 %), not the list above. Change the defaults in
     `app/params.c` if the owner wants the list above.
4. Write the 16 banks, then set `banks_made`. Show "MAKING PRESETS" while it runs (16 erases, about 1 s with sliced
   erase).
5. Slots 1–4 start on presets 1, 2, 3, 4. Afterwards the slots start on whatever settings remembers.
6. *Optional* (Q6): re-roll presets 1–32 by holding SAVE while powering on, with a confirm on screen. It never touches
   33–64.

**The 32 names** (≤ 18 characters, uppercase so the name editor's character set covers them):

```
 1 MANDELBROT MADNESS   2 FRACTAL FUN          3 JULIA JAMS           4 JULIA SET & MATCH
 5 BURNING SHIP AHOY    6 STAIRWAY TO CANTOR   7 CANTOR SING          8 TAKAGI ME HOME
 9 BLANCMANGE A TROIS  10 RIEMANN IN BLACK    11 RIEMANN SUM-THING   12 WEIERD SCIENCE
13 STRASSE PARTY       14 SELF SIMILARITEA    15 ITERATE & GREAT     16 ESCAPE TIME TRAVEL
17 INFINITE ZOOMBA     18 ZOOM WITH A VIEW    19 BROWNIAN DOWN       20 FRACTALICIOUS
21 STRANGE ATTRACTIVE  22 HAUSDORFF & AWAY    23 SIERPINSKI SLOPES   24 FRACTALLY SPEAKING
25 MULTIBROT MOB       26 COASTLINE CRUISE    27 FERN-TASTIC         28 RECURSIVE RAVE
29 1.26 DIMENSIONS     30 PEANO BUTTER        31 NOWHERE SMOOTH      32 KOCH ON THE ROCKS
```

### 5.4 The SAVE page

```
 SAVE                                 TO 07
 ┌──────────────────────────────────┐
 │  J U L I A   J A M S _           │   big letters, the cursor's letter highlighted
 └──────────────────────────────────┘
 NOW IN 07: JULIA JAMS                    (dim: what the slot holds, which will be overwritten)
 SLOT 07 | CURSOR 11 | LETTER _ | SPACE/DEL
```

- On entering, SLOT = the edited slot's preset number, and the name = its working copy's name.
- **K1 SLOT** 1–64 shows that slot's current name below. **K2 CURSOR** 0–17. **K3 LETTER** cycles through `" "`,
  A–Z, 0–9, `- ! ? . ' & +` at the cursor. **K4 SPACE/DEL**: right inserts a space at the cursor, left deletes the
  letter at the cursor.
- **SAVE (short) writes**: the working copy with the new name goes into SLOT. The edited slot now runs preset SLOT,
  the dirty flag clears, and "SAVED TO 07" shows. HOME (or any page button) leaves without saving.
- Factory slots 1–32 can be overwritten. Nothing is write-protected.

---

## 6. The pages in detail

### 6.1 FX1 FILTER

- **CUTOFF** 20 Hz–20 kHz, as v1's `cut_of`. **RESO** 0–100 %. **DRIVE** 0–100 % (tanh-style `f_soft`, before the
  filter, as now).
- **TYPE**: LOW, HIGH, BAND, NOTCH, PEAK, LOW24.
  - All but LOW24 are outputs of the existing TPT SVF, per voice. For example, notch = low + high, and peak = low −
    high.
  - LOW24 runs two SVFs in series, so it costs twice as much per voice. Drop it if the CPU measurement says so.
- v1's FLT ENV and keytrack: keytrack stays as a fixed 0.5. FLT ENV becomes a default matrix row, ENV2 → CUTOFF
  (section 7.5).
- Long press FX on this page bypasses the filter (`P_FLT_ON`).

### 6.2 FX2 DELAY

- **TIME** 10–740 ms. **REPEAT** 0–95 %. **MIX** 0–100 %.
- **SYNC** OFF/ON. When on, the TIME knob shows divisions instead (1/32 … 1/2, dotted and triplet). These are stored
  as a separate value `P_DLY_DIV`, as v1 did with `P_LRATE`/`P_LDIV`. A division longer than 740 ms at the current
  tempo is halved until it fits, and the footer shows it with a `½` mark.
- **Memory:** per slot, an int16 line at 22.05 kHz (write every other sample after a 2-tap average, read with linear
  interpolation and a 1-pole low-pass at ~9 kHz). 16,384 samples = 743 ms = 32 KiB per slot. See section 10.

### 6.3 FX3 CHORUS / FLANGER (my choice for the third effect)

- **TYPE**: CHORUS (3 taps, 7–20 ms, no feedback, the taps spread across L/R, so it adds **stereo width**) or FLANGER
  (1 tap, 0.3–6 ms, feedback ±70 %).
- **RATE** 0.05–8 Hz. **DEPTH** 0–100 %. **MIX** 0–100 %.
- Its own sine LFO, from `f_sin_turn`.
- Memory: a float line of 1,024 samples per slot (23 ms; 4 KiB).
- Order in a slot: voices (osc → drive → filter → amp) → slot sum → chorus → delay → LEVEL/PAN → mix of the 4 slots →
  master. Today the output is mono into L=R. Chorus and PAN make it stereo.

### 6.4 ENV1 (amp) and ENV2 (modulation)

- ENV1 = v1's amp ADSR, per voice.
- ENV2 = a second ADSR per voice, the same code, used only as a matrix source (unipolar 0–1).
- An ADSR stage's time is read when the stage starts, so modulated times act per note. Sustain is read continuously.

### 6.5 LFO1, LFO2

- Each LFO is one per slot (not per voice), read from its own fractal window: a 256-point table, as v1's
  `fz_lfo`/`syn_set_lfo`, now 2 per slot.
- **RATE** 0.05–30 Hz (v1's `lfohz_of`), or divisions when SYNC is on. **SYNC** OFF/ON.
- **RETRIG**:
  - FREE: never restarts.
  - NOTE: restarts on every note-on in its slot.
  - FIRST: restarts on a note-on when no other key is held in the slot.
- **PHASE** 0–355° in 5° steps: the start point on retrigger, and in FREE an offset from the transport, so LFOs locked
  to the clock line up after PLAY.
- Depth and destination are gone from these pages. Every routing is a matrix row.
- Long press LFO toggles the LFO whose page is shown.

### 6.6 EDIT1 / EDIT2 and MORPH2

- EDIT1: **ZOOM, X, Y, DETAIL**. EDIT2: **MORPH, MORPH2, EDGE, FUNCTION**. These act on the window chosen by context
  (section 3.1). Since the owner's third request (section 13, "Before P7"): EDIT3/EDIT4 are the same for OSC2, then
  MIX; a short EDIT opens OSC1, a long EDIT on an LFO/ARP/SEQ page opens that window, and FUNCTION also lists the
  basic shapes.
- The main area shows the window being edited, as v1's oscillator page did (ghost trace, minimap for 2-D).
- **MORPH2** is new. It is stored in v2's `fr_view_t` (section 6.11) at the same 0–1000 resolution as MORPH. Its
  meaning per function:

| Function | MORPH (v1) | MORPH2 (new) | Note |
| --- | --- | --- | --- |
| WEIER | roughness *a* | integer base *b* ∈ {2,3,4,5,6,7} | integer bases keep the Q32 phase exact (`bⁿ·x` is a 32-bit multiply) |
| TAKAGI | weight *w* | skew of the tent (asymmetric triangle) | |
| CANTOR | middle gap | left/right asymmetry of the kept parts | |
| RIEMANN | exponent *p* | power of *n* ∈ {2,3,4} (`sin(2π nᵏ x)`) | `nᵏ·x` stays an exact 32-bit integer multiply |
| FBM | persistence *g* | seed (a new noise) | |
| MANDEL | power *d* | tilt of the scanline about the window centre (±45°) | |
| JULIA | angle θ | radius \|c\| 0.60–0.85 (v1 fixed 0.7885) | |
| SHIP | contrast | tilt of the scanline (±45°) | |

`fr_prep` gets the new parameter. The RMS height (`fr_measure`) keeps every setting at the same loudness. MORPH2 must
change the sound gradually too (section 6.11): the integer choices (the Weierstrass base, the Riemann power) blend
between neighbouring integers. For example, MORPH2 between base 3 and base 4 sums both series, weighted by the
fraction. Each series keeps its exact Q32 phase.

### 6.7 GLO1 / GLO2

- GLO1: **SCALE** (40, below), **ROOT**, **TEMPO** (global), **LATCH** OFF/ON (per preset).
- GLO2: **SWING** (global), **VOICES** (per preset: the slot's polyphony limit, 1–8), **KEY LOCK** (per preset),
  **THEME** (global).
- **LATCH** (per slot): keys stay held after release. A new press after every key is up replaces the held chord. With
  ARP on, the latched notes are the ARP's pool. This is how a slot keeps playing while another slot is edited (section
  8). ARP's v1 mode OFF/ON/LATCH becomes ARP on/off (long press) plus LATCH here.
- **The scale view** (main area): the keyboard picture from v1's GLO page.
- **More scales.** `music.c` has 16 now (`NSCALES`, `LEN[]`, `IV[][]`, `SCALE_NAME[]`). Add these 24 for 40 in all
  (names ≤ 10 characters for the footer):

```
HARM MAJOR  0 2 4 5 7 8 11      DBL HARM   0 1 4 5 7 8 11      HUNG MINOR 0 2 3 6 7 8 11
HUNG MAJOR  0 3 4 6 7 9 10      PHRYG DOM  0 1 4 5 7 8 10      NEAP MINOR 0 1 3 5 7 8 11
NEAP MAJOR  0 1 3 5 7 9 11      LYD DOM    0 2 4 6 7 9 10      LYD AUG    0 2 4 6 8 9 11
ALTERED     0 1 3 4 6 8 10      DIM HW     0 1 3 4 6 7 9 10    DIM WH     0 2 3 5 6 8 9 11
AUGMENTED   0 3 4 7 8 11        BEBOP DOM  0 2 4 5 7 9 10 11   BEBOP MAJ  0 2 4 5 7 8 9 11
PROMETHEUS  0 2 4 6 9 10        ENIGMATIC  0 1 4 6 8 10 11     PERSIAN    0 1 4 5 6 8 11
KUMOI       0 2 3 7 9           IWATO      0 1 5 6 10          PELOG      0 1 3 7 8
EGYPTIAN    0 2 5 7 10          YO         0 2 5 7 9           RYUKYU     0 4 5 7 11
```

`IV` rows stay 12 wide; `LEN` reaches 8 (the diminished and bebop scales). Check `scale_quantize`/`scale_degree` with 8-note
scales in `host/tests`.

### 6.8 HOME: preset and oscilloscope

```
 2·07 JULIA JAMS*                 C MAJ 120 ▶ ••••
 ┌──────────────────────────────────────────────┐
 │  07                                          │  big number (FONT_L) and name (FONT_M)
 │  JULIA JAMS*                                 │
 │  ~~~~~~~~ oscilloscope (240 × 110) ~~~~~~~~  │
 └──────────────────────────────────────────────┘
 LEVEL 80 | PAN C | OCTAVE 0 | GLIDE 0
```

- **The tap:** at the end of `app_render`, the master mix (L+R)/2 goes into a 1,024-sample int16 ring, with a
  `volatile uint32_t` write index (written by the render, read by the main loop: no locks needed for a display).
- **The trigger**, in the main loop each frame:
  - If the edited slot has a sounding note, take its period *T* (from its frequency) and draw **2 periods** across 240
    px, starting at the latest rising zero crossing that leaves 2*T* of history. The trace then stands still on a held
    note.
  - Otherwise, free-run at about 10 ms across the screen.
- Draw a peak-hold min/max line for each pixel column (like `draw_cols`), in C_HI, with a dim centre line.
- HOME K1–K4 (*proposed*, Q2):
  - **LEVEL** 0–100: the slot's volume, also a matrix destination.
  - **PAN** L50–R50.
  - **OCTAVE** −3..+3: v1's `P_OCT`, now per slot.
  - **GLIDE** 0–1 s: portamento. New, but cheap: a 1-pole slide of the voice's pitch in octaves.

### 6.9 ARP: only the pressed notes, the nearest one plays

- **The pool** = the keys held (or latched) in the slot, **sorted by pitch**. There is no octave expansion (v1's
  OCTAVES goes).
- **On screen**, each pool note is a horizontal line across the ARP window, labelled with its name at the left edge.
  The lines are evenly spaced: note *i* of *n* (0 = lowest, at the bottom) sits at window height `y_i = −1 + (2i + 1)/n`.
  The playhead is a vertical line at the current step's x. The note being played is highlighted.
- **The note at a step** is the pool note whose line is nearest the curve's value at the step's x:
  `i = clamp(floor((v + 1)/2 · n), 0, n−1)`. That is the same banding as v1's `mus_arp_index` with the octave factor
  removed, so the change in `synth.c` is small: `pool = n_held`, and no `oct`.
- **TRIGGER** (ARP SET K4):
  - STEP: every step plays its nearest note (v1's behaviour; *proposed default*).
  - CHANGE: a note plays only when the nearest note differs from the last one played. This is "played when the graph
    is nearest that note" taken literally. Q5 asks which default the owner wants.
- ARP SET: **RATE**, **GATE**, **STEPS** as v1 (`P_ADIV`, `P_AGATE`, `P_ASTEPS`), and **TRIGGER**. Before P7 TRIGGER
  became **MODE**, with the usual order modes too (section 13, "Before P7").

### 6.10 REC: recording the sequence

As changed by the owner's fourth request (Appendix E; phase 5 built the first version, section 13 "P5").

- **The data:** `rec[32]` in the preset. Each step is **GEN** (play the fractal's note), **REST**, **SUSTAIN** (the
  note before it holds on through this step: a note's length in steps), or a recorded MIDI note with its velocity.
  (`REC_GEN 0`, `REC_REST 1`, `REC_TIE 2`, notes from 3.)
- **The SEQ's FUNCTION** (SEQ page, K4) has **RECORD** after the window's functions (registry value `P_SSRC`, ID 131;
  the window keeps its own function underneath). RECORD plays `rec[]`. Any other function plays **every step GEN**,
  but `rec[]` is kept, so turning back to RECORD plays the last recorded or edited sequence again. Turning from RECORD
  to the function the window already had keeps the window as it was; to another function resets it, as before. With
  RECORD the SEQ page draws the recorded steps over a dark curve (it still gives the GEN steps their notes) and says
  RECORD in the header.
- **Arm** with a press of REC: REC's light comes on and the REC page opens. Another press disarms and REC's light goes
  out. PLAY's LED only shows the transport (green while it runs).
- **A long press of REC clears**: every step becomes REST and FUNCTION becomes RECORD, a clean sheet to record on.
- **Recording or editing a step while FUNCTION is a window's** first takes the sequence as it plays: `rec[]` becomes
  every step GEN and FUNCTION becomes RECORD, then the step is written. So the new note is heard over what was playing.
- **Real time** (armed + transport running): a key pressed during the first 60 % of a step writes that step,
  otherwise the next step. The note sounds as it is played. A step written in this pass is overwritten by a later
  press in the same pass. Steps not played keep what they had (overdub). **A key held across steps**: at its release
  the steps it was held through become SUSTAIN (the step it is let go in too, if past its half).
- **Step** (armed + transport stopped): each key press writes the step at the cursor and moves the cursor on, wrapping
  at STEPS. REST and SUSTAIN are entered with K2 on the REC page.
- **The REC page:**
  - The sequence as bars: generated steps dim, recorded ones bright, rests as gaps, SUSTAIN as the bar before it
    carried on, a box around the cursor. "STEP 4: SUSTAIN" at the top; "ALL GEN" at the right while FUNCTION is not
    RECORD, a red square and REC / STEP REC while armed.
  - **K1 STEP**: the cursor.
  - **K2 NOTE**: edits the cursor's step: GEN ← REST ← SUSTAIN ← the fractal's note there ← … by semitones up to G9
    (a fast spin: octaves). Turning to GEN gives the step back to the fractal.
  - **K3 GATE**: the SEQ gate, v1's `P_SGATE`, moved here because SEQ SET is full.
  - **K4 KEYS**: TRANSPOSE/PLAY, v1's `P_SKEYS`.
- **Playback:** a note followed by SUSTAIN steps is started with a gate through them all, GATE applying in the last
  one; a SUSTAIN after a rest is silent. A SUSTAIN at step 1 holds the last step's note on across the loop.
- **Transposing recorded notes**: with KEYS = TRANSPOSE and a shift of *t* scale degrees, a recorded note in the
  scale moves to `scale_note(scale, root, scale_degree(note) + t)`. A note outside the scale moves by the semitones
  that the shift moves the root degree. This stays in key where the note was in key.
- **Presets stored before this** (their `nvals` doesn't reach `P_SSRC`): one with recorded steps loads with FUNCTION
  RECORD, since its steps played; a stored note 2 (D-1) becomes 3.

### 6.11 Finer waveform editing and smooth X/Y (Appendix B)

**The aim:** a slow turn of any waveform knob changes the waveform (and the sound) by a small step, never a jump,
and X and Y can be swept smoothly by hand or by the matrix. There are three parts: finer stored values, finer
steps per detent, and tables that follow quickly.

**1. Finer stored values: v2's view struct.** v1's `fr_view_t` holds `morph` 0–100, `detail` 0–10 and `zoom` in
quarter-octaves. v2 replaces it (the preset stores the new form; the v1 migration converts):

```c
typedef struct {                   /* 20 bytes */
    uint32_t x;                    /* window centre, Q32 of the period (1-D) or of 4.0 on the real axis (2-D), as v1 */
    float y;                       /* as v1 */
    int16_t zoom;                  /* 1/16 octave (v1: 1/4): FR_ZOOM_PER_OCT 16; width = 2^(-zoom/16) */
    uint16_t morph, morph2;        /* 0..1000 (v1 morph: 0..100) */
    uint8_t func, edge;
    uint8_t detail;                /* 0..100 = tenths of v1's 0..10 (FR_DETAIL_DEFAULT 60) */
    uint8_t rsv;
} fr_view_t;
```

Migration from v1: `zoom × 4`, `morph × 10`, `detail × 10`, `morph2` = the function's default.

**2. Steps per detent** (slow turn = the finest step; acceleration ×4 / ×16, section 4.3):

| Value | v1 per detent | v2 slowest detent | v2 fastest (×16) |
| --- | --- | --- | --- |
| ZOOM | ¼ octave (½ coarse) | 1/16 octave | 1 octave |
| X | 1/32 window (1/256 with SEL) | **1/1024 window = one table sample** | 1/64 window |
| Y (1-D) | 1/16 window height (1/64) | 1/256 height | 1/16 height |
| Y (2-D scanline) | 1/32 window width (1/256) | 1/1024 width | 1/64 width |
| MORPH, MORPH2 | 1 % (2 % coarse) | 0.1 % | 1.6 % |
| DETAIL | 1 octave / 24 iterations | 0.1 octave / ~2.4 iterations | 1.6 octaves |
| FUNCTION, EDGE | one item | one item (no acceleration) | |

- **Fractional DETAIL** (1-D): the octave count becomes `oct + frac`. The last octave's amplitude is multiplied by
  `frac`, so detail fades in and out instead of switching a whole octave on or off. For 2-D, `maxit` follows DETAIL in
  ~2.4-iteration steps. The smooth escape time keeps those steps small.
- **Fractional ZOOM** needs no new maths: the width is `2^(-zoom/16)`, and `fr_prep` already works from the width.
  `fr_zoom_max` is multiplied by 4.
- **FUNCTION and EDGE** are inherently steps. The per-voice table crossfade (section 7.4) stops them clicking.
- The footer shows the finer values: ZOOM as ×2^n with two decimals (×2^3.25), X as the window's position in
  periods (0.4183), Y as a percentage of the height, MORPH/MORPH2 with one decimal (47.3 %).

**3. Tables that follow quickly: three rebuild paths.** v1 rebuilds the whole window for any change, 32 points per
slice (`jobs_run`). That is too slow to follow a smooth turn or an LFO on X. The new window job (`app.c` jobs, used
both for knob edits and for matrix modulation) chooses the cheapest path that gives an exact result:

| What changed | Path | Cost (OSC, 1024 points) |
| --- | --- | --- |
| Only **Y**, 1-D function | **Re-finish**: run `fr_finish` (offset + EDGE fold) again on the window's cached unfolded values, then the mip build | O(N) + the mip: no fractal evaluation. Every frame is affordable. |
| Only **X**, 1-D, or 2-D with tilt 0, and the shift is a whole number *k* of sample spacings | **Slide**: move the cached values by *k* and evaluate only the *k* new points, then finish and the mip build | *k* evaluations instead of 1024 (a slow detent: *k* = 1) |
| Anything else, or \|k\| ≥ N, or a non-whole shift | **Full rebuild**, sliced as in v1 | 1024 evaluations |

- The slide path needs X to change in whole sample spacings: `width / 1024` in Q32 units, rounded. When X is being
  turned or modulated, the view's X is snapped to that grid relative to the last full build. A full rebuild at the
  exact X follows within half a second of the movement stopping.
- **Normalisation during movement:** while X or Y is moving (by hand or by modulation), the paths keep the window's
  mean and height from the last full build instead of measuring again. Moving then never makes the level pump. The
  next full rebuild measures again.
- Each window keeps its **cached unfolded values** (before `fr_finish`). The memory is in section 10.
- **Rebuild policy:** if the view changes while a full rebuild is running, the rebuild is restarted from the newest
  view only if it is less than half done. Otherwise it finishes and a new one starts. A continuous turn therefore
  still shows intermediate results.
- The edited slot's windows have priority over the others' in the job time, so what is on screen keeps up with the
  knob.
- The LFO, ARP and SEQ windows (256 points) use the same three paths. An ARP or SEQ window that moves recomputes its
  step values (`fz_arp_v`, `mus_seq_build`) from the new window, so modulating them changes the patterns live.

### 6.12 RANDOMIZE (Appendix C)

- **Where:** on EDIT1 or EDIT2, a **long press of EDIT** randomizes the edited slot. EDIT's long press was unused (Q9),
  and the four knobs of both EDIT pages stay as they are. The header shows "RANDOMIZED · HOLD EDIT: UNDO" for 3 s.
- **What changes** (before P7 the owner asked for the sound only: ARP and SEQ settings are kept, and factory presets
  and RANDOMIZE draw 1–2 rows; section 13, "Before P7"). As first built (Q13): every preset value of the edited slot, drawn exactly as factory presets 1–32 are
  (section 5.3): each registry value from its random range `rlo..rhi`, the five windows' views, 2–4 matrix rows from
  the curated list. **Not** changed: global values (TEMPO, SWING, THEME), the name, LEVEL (stays as it was, so the
  volume doesn't jump), VOICES, and the recorded steps.
- **The draw:** the same function as the first-run generation (`presets.c`, `pre_randomize(preset_t *, uint32_t
  *rng)`), so the two can't drift apart. The PRNG (xorshift32) is reseeded from `plat_ticks24()` at the press: every
  press gives a new sound.
- **Undo:** the working copy before the draw is kept (one preset, ~0.9 KB of RAM). A long press of EDIT within 3 s
  of the draw restores it; after that a long press randomizes again. The stored preset is untouched until SAVE, so
  reloading it with PRESET is also an undo.
- The slot becomes dirty (`*`). Notes sounding in the slot keep playing; the windows rebuild through the normal jobs,
  and the table crossfade (section 7.4) stops the swap clicking.
- Host test: `8_presets.txt` (or its own `14_random.txt`): long EDIT on EDIT2 changes values, every value inside its
  random range, LEVEL and the globals unchanged, `*` shown, and long EDIT again within 3 s gives the old values back.

---

## 7. The modulation matrix (SEL; EDIT since Appendix H)

### 7.1 The page

```
 MATRIX                                    2·07 JULIA JAMS*
  1 LFO1  → PITCH        +3%   ▮
 ▶2 ENV2  → CUTOFF      +45%   ▮▮▮▮▮      the edited row highlighted, a bar of the live amount
  3 LFO2  → X           -20%   ▮▮
  4 VEL   → AMP         +30%   ▮▮▮
  5 OFF                                   8 rows; scroll if the font needs it
 ROW 2 | SOURCE ENV2 | DEST CUTOFF | DEPTH +45%
```

- **K1 ROW** 1–8. **K2 SOURCE**. **K3 DEST**: every destination, grouped in page order and labelled `PAGE:NAME` in
  the footer cell (for example "FX1:CUTOFF", "M3:DEPTH"). **K4 DEPTH** −100..+100 %.
- Long press SEL bypasses the whole matrix.

### 7.2 Sources

| Source | Range | Rate | Notes |
| --- | --- | --- | --- |
| OFF | 0 | | |
| ENV1, ENV2 | 0..1 | per voice | |
| LFO1, LFO2 | −1..1 | per slot | the window's value at the LFO's phase |
| ARP | −1..1 | per slot, held for each step | the ARP window's value at the current step (whether or not the ARP is on) |
| SEQ1 | −1..1 | per slot, held for each step | the SEQ window's value at the current step |
| SEQ2 | 0..1 | per slot, held for each step | the step's accent (velocity rank, v1's `seq_vel`/127). *Proposed*, Q4. |
| VEL | 0..1 | per voice | the note's velocity |
| KEY | −1..1 | per voice | (note − 60)/48 |
| PRESS | 0..1 | per voice | the key's pressure (FM-1 `touch_*`; the build has "pressure"). MIDI channel pressure for MIDI notes. |
| RAND | −1..1 | per voice | a new value at each note-on |

### 7.3 Destinations

**Every registry value with `mod` set** (section 9.1):

- the 4 matrix depths (so rows can modulate rows, including on this page)
- three virtual destinations that aren't knobs: **PITCH** (±24 semitones at 100 %), **AMP** (a gain on the voice), and
  **WARP** (v1's phase-distortion of the oscillator)

Not destinations: THEME, TEMPO, SWING (global), VOICES, the on/off switches, the matrix SOURCE/DEST cells, the SAVE
and REC page controls.

### 7.4 How a value is computed

For each destination *d*:

```
eff = clamp(base_d + range_d · Σ_rows (depth_r / 100) · src_r)
```

Here `range_d = hi − lo` of the registry entry. A list value (TYPE, FUNCTION, SCALE, ...) rounds to the nearest item.
Matrix depths that are themselves destinations are worked out first, from their base values (one level: a row can't
change itself in the same pass).

Each destination has a **class**, and the class sets how often it is evaluated:

| Class | Evaluated | Destinations | Sources |
| --- | --- | --- | --- |
| **V** (voice) | each voice, every 32-sample chunk (`SYN_CHUNK`) | PITCH, AMP, PAN, WARP, LEVEL, CUTOFF, RESO, DRIVE, ENV1/ENV2 A/D/S/R, GLIDE | all |
| **S** (slot) | each slot, every chunk | delay and chorus values, LFO rate/phase, ARP/SEQ rate/gate/steps/density/range, filter TYPE, SCALE, ROOT, matrix depths | per-slot sources directly. A per-voice source (ENV, VEL, KEY, PRESS, RAND) uses the slot's **newest voice**. |
| **T** (table) | main loop, every frame, when it changes | **every waveform value of every window**: ZOOM, X, Y, DETAIL, MORPH, MORPH2, EDGE, FUNCTION of OSC, LFO1, LFO2, ARP, SEQ (40 destinations) | as S |

For class T, the modulated view is worked out in the main loop each frame, at the editing resolution of section 6.11
(X in table samples, Y in 1/256 heights, zoom in 1/16 octaves, MORPH/MORPH2 in 0.1 %). When it differs from what was
last built, the window takes the cheapest rebuild path of section 6.11:

- **X and Y modulation use the slide and re-finish paths**, so they update **every frame (60 times a second)** in
  every slot. An LFO on X sounds like a smooth wavetable scan, and an LFO on Y like a smooth wavefolder sweep. This
  is the owner's main case (Appendix B) and the reason for those paths.
  - X modulation moves at most 1024 samples a frame on the slide path. Beyond that (a deep, fast X sweep at a high
    zoom) it falls back to full rebuilds and becomes stepped. The footer cell shows a small `~` while a window is
    stepping.
- **ZOOM, DETAIL, MORPH, MORPH2, FUNCTION, EDGE** (and Y of 2-D functions, whose scanline must be evaluated again)
  need full rebuilds:
  - The OSC tables (1024 points + mip) go round-robin over the slots with at most one in flight, in `jobs_run`'s time
    slice, the edited slot first. They follow a modulation at roughly 10–30 updates a second, depending on the
    function and DETAIL: stepped, but small steps at the new resolution.
  - The LFO/ARP/SEQ windows (256 points) are 4× cheaper.
- **Every table swap is crossfaded per voice** over one chunk (32 samples), so neither path clicks. Both tables are
  read during the fade. The old table is kept until every voice has finished its fade (a generation counter per
  slot).
- **The limit:** windows are per slot, not per voice. A per-voice source routed to a waveform value (ENV1/ENV2, VEL,
  KEY, PRESS, RAND → X, for example) follows the slot's newest voice, so it acts per note for one note at a time.
  True per-voice waveforms would need a table per voice, which neither memory nor CPU allows.

### 7.5 Default rows when converting v1 sounds and in INIT

v1's sound converts to:

- row 1: LFO1 → (v1's LFO DEST) × v1's DEPTH
- row 2: ENV2 → CUTOFF × v1's FLT ENV, with ENV2 = ENV1's times

INIT has every row OFF.

---

## 8. Four engines (ALGO)

The owner's fourth request (Appendix E) changes phase 7: the four slots are not four copies of one synth but **four
different instruments**, all running at once, sharing one clock. ALGO picks the one being played and edited.

> **Changed by the owner's fifth request (Appendix F, 2026-12-08):** slots 1–3 now run one engine, FRACTAL, whose
> voices carry STRING (8.4) and CHAOS (8.5) as layers beside the oscillators; slot 4 stays DRUMS (8.6) with more
> controls per drum. Each slot has 32 presets, 16 factory and 16 INIT. Sections 8.1–8.7 describe phase 7 as first
> built; Appendix F says what changed.

> **Changed again by the owner's sixth request (Appendix G, 2026-12-08):** the layers are gone. A FRACTAL voice has
> four identical oscillators, and STRING and CHAOS (simplified: one Rössler attractor) are functions any of them may
> have, beside the fractals, the basic shapes and the new ETCHSKETCH. The EDIT group is MIX1, MIX2 and two pages per
> oscillator.

### 8.1 The engines

| Slot (ALGO) | Engine | What it is | Colour (default) |
| --- | --- | --- | --- |
| 1 | **FRACTAL** | this firmware's synth as built: OSC1 + OSC2 fractal windows, MIX, ARP, SEQ, REC | THEME (CYAN) |
| 2 | **STRING** | Karplus–Strong plucked and bowed strings, excited by a fractal window (section 8.4) | GREEN |
| 3 | **CHAOS** | strange-attractor oscillators played in tune; the attractor's bifurcation parameter is the timbre (section 8.5) | AMBER |
| 4 | **DRUMS** | 8 synthesized drum voices and a drum sequencer whose fills come from a fractal window (section 8.6) | RED |

- **The order** is the owner's (2026-12-07: "fractal, lorenz, chaos, drums", then "String, chaos" when asked what
  "lorenz" meant). Colours: slot 1 keeps the THEME it had (CYAN unless changed); each other slot takes the first
  colour no lower slot uses (GREEN, AMBER, RED, MONO), so an FM-1 that already chose a theme keeps it.
- **Each slot's engine is fixed** (Q15). ALGO turns 1 → 4 and wraps; the header shows the engine's name
  beside the preset number, in the slot's colour (section 8.8).
- **Shared by every engine**, one code path per slot: the clock and transport, HOME (LEVEL, PAN, OCTAVE, GLIDE where
  it means something), SAVE, GLO1/GLO2, the header and footer with its modulation tracks, LFO1/LFO2 (fractal windows,
  as now), the matrix (8 rows), FX1 filter, FX2 delay, FX3 chorus. The melodic engines (FRACTAL, STRING, CHAOS) share
  ARP, SEQ (with RECORD), REC, ENV1 and ENV2 too.
- **Per engine**: the voices, the EDIT group's pages, and for DRUMS the sequencer and its pages.

### 8.2 The engine framework (phase 7a)

- **Synth side**: a slot has an `engine` number. Each engine owns its voices (no shared pool across engines: their
  voice states differ in size and kind): FRACTAL 8 voices (as now), DRUMS 8 (one per track), STRING 6, CHAOS 4
  (proposed). An engine is a small table of functions: note on, note off, render the slot's voices into the slot
  buffer, and its per-slot control-rate work. `synth_render` loops over the slots: the engine's voices, then the slot's
  filter (per voice for the melodic engines, on the bus for DRUMS), chorus, delay, LEVEL/PAN, and the mix. The event
  ring already carries the slot.
- **App side**: the page ring is per engine (`PG` lists by engine; shared pages appear in every ring, in the same
  order, so muscle memory carries over). Registry entries get an engine mask, so the footer, the matrix's destination
  list, RANDOMIZE and the factory draw use only the edited slot's engine values plus the shared ones. Registry IDs stay
  stable and appended; all engines fit in the 246 values a preset has room for (about 132 today, ~45 for DRUMS, ~16
  each for STRING and CHAOS).
- **Presets per engine**: `preset_t` keeps its size and layout; a stored registry value `P_ENGINE` says which engine
  it is for, and a slot never loads another engine's preset. FRACTAL keeps its 64 presets (bank objects 2–17). STRING,
  CHAOS and DRUMS get 16 presets each in 4 new bank objects apiece: objects 18–29 at 0xA4000..0xBBFFF (STRING 18–21,
  CHAOS 22–25, DRUMS 26–29; free before; object numbers never renumbered). PRESET steps through the slot's own engine's presets. Each engine's factory set
  (8 named sounds from a curated random draw, 8 INIT) is made on the first run that finds its banks missing, so an
  FM-1 that already has FRACTAL banks keeps them. Backup and the factory remake (SAVE held at power-on) include them.
- **Settings** ("FRC2"): the four slots' preset numbers are already there; the engines are fixed, so nothing new.
- **Keys** play the edited slot only; a held key releases on the slot that started it. LATCH keeps a slot playing
  while another is edited. **MIDI in**: channel 1–4 → slot 1–4, other channels → the edited slot (Q11). MIDI out: each
  slot's notes on its channel (DRUMS: the tracks as GM drum notes on channel 10, proposed).
- **Loading a preset into a slot**: that slot's voices release with a 5 ms fade; the other slots play on.

### 8.3 FRACTAL (slot 1)

Everything built up to now, unchanged. Only slot 1 runs it, which settles the "Before P7" memory note: one set of
OSC1/OSC2 tables (81 KB of pool) instead of four.

### 8.4 STRING: Karplus–Strong strings with a fractal pluck (slot 2, phase 7b)

- **The voice**: a delay line one period long (1,024 floats: down to 43 Hz; lower notes play an octave up) with a
  first-order allpass for the fractional part of the period (tuned so the pitch is within 10 cents, the loop
  filter's own delay subtracted), a one-pole loop low-pass (**DAMP**: dark nylon to bright steel), a loop gain from
  **DECAY** (the time to −60 dB, 0.1–20 s, compensated per pitch so high and low notes ring alike), and a dispersion
  allpass (**STIFF**: the stretched, inharmonic partials of a piano or a metal bar).
- **The pluck is a fractal**: the string is filled with one period of the slot's **EXCITE window** (a window like
  OSC1's, any fractal or basic shape, built by the same jobs at 256 points) scaled by the velocity, plus a **NOISE**
  amount. **POSITION** combs the excitation (plucked near the bridge: bright and thin; in the middle: round, no even
  harmonics). Turning the window's X or FUNCTION changes the string's tone note by note, which plain Karplus–Strong
  can't do.
- **BOW**: a continuous excitation (the EXCITE window read at the note's pitch with a little noise, times ENV1), so a
  held key sustains like a bowed string; at 0 it is a pure pluck that ENV1's release can cut short.
- **BODY**: two resonant band-passes after the voices (**SIZE** moves them from ukulele to cello) and **SPREAD**, which
  pans the voices apart.
- **Pages** (the EDIT group): EDIT1 EXCITE (ZOOM, X, Y, FUNCTION; draws the excitation), EDIT2 (MORPH, MORPH2, EDGE,
  NOISE), EDIT3 STRING (DECAY, DAMP, POSITION, STIFF; draws the newest voice's string moving, 30 times a second),
  EDIT4 BODY (BOW, BODY, SIZE, SPREAD), EDIT5 STRUM (below; in the place FRACTAL's MIX page has). ARP, SEQ, REC,
  ENV, LFOs, FX and the matrix as FRACTAL. DECAY, DAMP, POSITION, STIFF, BOW, NOISE, BODY, SIZE, SPREAD and the
  window's values are matrix destinations.
- **STRUM** (the owner's request, 2026-12-08: "add a strum effect to the arpeggiator and sequencer in the string
  engine"). EDIT5's knobs:
  - **STRUM**: OFF, or 2–60 ms from one string to the next. On, each ARP step plays every held note (up to six) as
    one stroke, in place of one note.
  - **STROKE**: DOWN (the lowest string first), UP, ALTERNATE (down, up, ...; the SEQ's PLAY starts it down) or
    FRACTAL (the ARP's or SEQ's window at that step: below the middle strokes up).
  - **CHORD**: what a SEQ note plays: NOTE (one string), TRIAD, SEVENTH (stacked thirds in the key: degrees +2,
    +4, +6; a note outside the key, or the CHROMATIC scale, a major chord) or POWER (+7, +12). A chord is strummed
    when STRUM is on and sounds at once when it is off.
  - **RING**: off, the strings stop with the step's GATE; on, they ring until the next stroke (ENV1's release).
  - Each string of a stroke is 6 velocity steps softer than the one before. The page draws six strings and when the
    stroke reaches each.

### 8.5 CHAOS: strange attractors played in tune (slot 3, phase 7c)

- **The idea**: each voice integrates a chaotic flow in 3-D (**SYSTEM**: Rössler by default, Lorenz, Thomas,
  Halvorsen) and plays a projection of its orbit. The integration step is set from the note so that one turn around the
  attractor takes one period: the orbit becomes a pitched waveform that never quite repeats.
- **CHAOS** is the system's bifurcation parameter (for Rössler, *c* from about 2 to 6). Turning it walks the
  period-doubling road: period 1 (a clean tone), 2 (a sub-octave appears), 4, 8 … then chaos (a breathing, noisy edge
  around the note), with windows of order inside it. That cascade is the Feigenbaum fractal, so the knob is a window
  onto a fractal, as the oscillator is in FRACTAL. **SHAPE** is the second parameter (Rössler *a*).
- **Keeping it in tune**: the period of a turn drifts with CHAOS, so each voice times its turns at a Poincaré section
  (x crossing 0 upwards) and a slow loop trims the step until the average turn matches the note. **LOCK** sets how
  hard (0 lets it wander). **SYNC** restarts the orbit from a fixed seed point every 1–16 turns, which makes any CHAOS
  setting repeatable, like a wavetable.
- **The sound**: **VIEW** turns the projection (x, y, z mixed), then a DC blocker, a gain normalised per system, soft
  clipping, and **FOLD** (wavefolding). **DRIFT** wanders CHAOS slowly and differently in each voice. Integration is
  float only: RK2 (midpoint), 2× oversampled with a half-band filter, and a guard that restarts a voice whose state
  grows past a limit or turns to NaN.
- **The screens**: EDIT1 draws **the attractor itself**: the newest voice's orbit, 256 points a frame, as VIEW projects
  it, a live strange attractor. EDIT2 draws **the bifurcation diagram** of the system over the CHAOS range (computed in
  the main loop in slices whenever SYSTEM or SHAPE change: 240 columns of Poincaré values) with a cursor at the
  current CHAOS, so the player sees where the doublings and the windows of order are.
- **Pages**: EDIT1 ATTRACTOR (SYSTEM, CHAOS, SHAPE, VIEW), EDIT2 ORBIT (LOCK, SYNC, FOLD, DRIFT). CHAOS, SHAPE, VIEW and
  FOLD are matrix destinations, per voice every chunk: an LFO or ENV2 on CHAOS sweeps a note through the cascade.

### 8.6 DRUMS: a synthesized drum machine and sequencer (slot 4, phase 7d)

- **8 tracks**, a voice each (a new hit restarts it; the hats choke each other):

  | Track | Synthesis |
  | --- | --- |
  | KICK | sine with pitch and amp envelopes, a click |
  | SNARE | two tones + filtered noise |
  | CLAP | three noise bursts and a tail through a band-pass |
  | CLOSED HAT, OPEN HAT | six square "metal" oscillators + high-passed noise |
  | TOM | sine with a pitch envelope (TUNE spans floor to high tom) |
  | PERC | two squares through a band-pass (cowbell to rim shot) |
  | FRACTAL | a short tone read from the GROOVE window's table, its pitch from the scale: a melodic, metallic voice |

- **Per track**: TUNE, DECAY, TONE (each voice's character: click, snap, noise colour), LEVEL, PAN, DRIVE.
  EDIT1 KIT (TRACK, TUNE, DECAY, TONE), EDIT2 MIX (TRACK, LEVEL, PAN, DRIVE). TRACK picks the track; so does the last
  drum key played. FX1–FX3 act on the drum bus. No ARP or ENV pages; ENV2 is not a source here.
- **The sequencer**: 8 tracks × up to 32 steps (STEPS and RATE for the kit, swing from GLO). Each step is OFF, HIT or
  ACCENT: 2 bits, so 8 × 32 steps are 64 bytes, the size of `rec[]`, which holds them in a drum preset.
- **Each track has a FUNCTION, as the melodic SEQ does since Appendix E**: **RECORD** (its programmed steps) or a
  generator: **GROOVE** (the kit's fractal window, ZOOM/X/Y/FUNCTION on the SEQ page, read at the track's own offset:
  a hit where it rises above the track's DENSITY, an accent well above it) or **EUCLID** (DENSITY hits spread evenly
  over the steps, ROTATE shifts them). Editing a step of a generated track takes it (it becomes RECORD with the
  generated steps), as REC does for the melodic SEQ.
- **Pages**: SEQ is the grid (8 rows × the steps, the playhead, the selected track bright, each row's FUNCTION named at
  the left) with the GROOVE window behind it on K1–K4; SEQ SET (STEPS, RATE, and for the selected track FUNCTION and
  DENSITY); REC (TRACK, STEP, VALUE, ROTATE).
- **Keys**: keys 1–8 (F3–C4) play the 8 tracks with velocity. Armed with the transport running, they record hits in
  real time (60 % rule as REC). Armed with the transport stopped, the 16 keys from F3 are steps 1–16 of the selected
  track (OCT+ shows 17–32): a press goes OFF → HIT → ACCENT → OFF, and the keys' LEDs show the pattern (half lit HIT,
  lit ACCENT) and the playhead. REC pressed arms, pressed again disarms, held clears every track to OFF, as for the
  melodic SEQ.
- **Matrix**: sources LFO1, LFO2, SEQ1 (the GROOVE curve at the step), SEQ2 (the step's accent), VEL, RAND;
  destinations the tracks' TUNE, DECAY, TONE, LEVEL, the GROOVE window and the bus FX.

### 8.7 Order of work

7a the framework (four slots, engines as stubs that are silent), then 7b STRING (it reuses the note path, ARP, SEQ and
REC, so it proves the framework with the least new UI), 7c CHAOS (new synthesis and the two new screens), 7d DRUMS
(the largest UI: the grid and step programming on the keys), 7e all four together on the owner's FM-1 (CPU, second
core, levels, factory sounds by ear). Section 13 has the checklist.

### 8.8 Each slot's own text colour (Appendix C)

Turning ALGO changes the screen's **text and accent colour** to the edited slot's, so it is obvious at a glance which
of the four instruments is being edited. No two slots share a colour. The font stays the same (fm1-base's Barlow
set): only the colour changes.

- **The colours** are the existing 5-colour themes (`palette_set`: GREEN, AMBER, CYAN, RED, MONO), which set `C_AMB`
  and `C_HI` (the values, titles and waveforms) over shared neutral greys. Defaults (as built): slot 1 the THEME it
  already had (CYAN), then the first free colour for each of slots 2–4 (GREEN, AMBER, RED). ALGO calls `palette_set(theme[edited slot])` and redraws everything.
- **THEME (GLO2) becomes per slot**: it sets the edited slot's colour. It is still a global value (stored in the global
  settings object as `theme[4]`, not in the preset), so loading a preset never changes a slot's colour. The choice
  skips colours another slot already uses, so the four always differ. With 5 themes and 4 slots there is always one
  spare.
- **Elsewhere on screen:** the header's 4 slot-activity dots (section 3.3) are drawn each in its own slot's colour, and
  the HOME oscilloscope trace uses the edited slot's colour. That needs each theme's two accent colours readable
  directly (a small table `slot_rgb(slot)`), not only through the current palette. As built in P7a, the edited slot's
  dot is grey while that slot is quiet.
- **Built in:** phase 1 adds the per-slot theme table with `NSLOTS 1`; phase 7a makes ALGO switch it. Host test
  `14_slots.txt` takes a screenshot of the same page in each slot and checks the colours differ.

---

## 9. Code structure

### 9.1 The parameter registry (`app/params.[ch]`, new)

This replaces `enum P_*` + `PD[]`. One table, in **ID order**. IDs are stable forever: new values are appended, and
removed values leave a `RESERVED` entry.

```c
typedef struct {
    uint16_t id;                 /* stable: the preset stores values by this */
    const char *name;            /* footer label, <= 9 chars */
    const char *page;            /* "FX1", "LFO2", ... for the matrix's DEST label */
    int16_t lo, hi, def;         /* integer range and the INIT default */
    int16_t rlo, rhi;            /* the random range for factory presets (rlo > rhi: keep def) */
    uint8_t coarse;              /* the fast-turn step */
    uint8_t fmt;                 /* F_NUM, F_PCT, F_TIME, F_CUT, F_HZ, F_DIV, F_LIST, F_MS, F_BPM, F_OCT, F_DEG, ... */
    uint8_t cls;                 /* MOD_NONE, MOD_V, MOD_S, MOD_T: whether and how it can be modulated */
    uint8_t scope;               /* SC_PRESET or SC_GLOBAL */
    const char *const *list;     /* F_LIST names */
} param_t;
```

The window fields (zoom, X, Y, detail, morph, morph2, edge, function) are not stored as registry values, because they
live in `fr_view_t`. They do have **registry entries for the matrix and the footer** (cls `MOD_T`, with a getter and
setter into the view), one set per window, so "LFO2:X" is a destination like any other.

### 9.2 Files

| File | Change |
| --- | --- |
| `app/params.[ch]` | new: the registry, value formatting (move `t_fix`/`fmt` out of `app.c`), the random draw |
| `app/presets.[ch]` | new: `preset_t`, the bank I/O, the name table, first-run generation, the names, v1 migration, `pre_randomize` (first run and RANDOMIZE) |
| `app/pages.c` | new: the page table, drawing of each page's main area (moved out of `app.c`, which is 1,200 lines now) |
| `app/app.c` | the contract, input (long press, acceleration, ring), slots, jobs, header/footer |
| `app/dsp/synth.[ch]` | slots, voice pool, ENV2, 2 LFOs with retrig/phase, filter types, delay int16/22 kHz + sync, chorus, the matrix evaluation (V and S classes), the scope tap, glide, per-voice table crossfade |
| `app/dsp/modmat.[ch]` | new (optional split): sources, rows, the evaluation |
| `app/dsp/fractal.[ch]` | MORPH2 per function (`fr_prep`, the evaluators) |
| `app/dsp/music.[ch]` | 40 scales, the nearest-note ARP without octaves, the record overlay in the SEQ build |
| `app/app.h` | `OBJ_BANK0..15`, `APP_STORE_MAP` entries, `FM1B_ERASE_SLICED 1`, backup macros |
| `app/fm1.toml` | `backup = true` (and `cpu2 = true` if section 11 needs it) |
| `app/words.tsv` | the new words (MATRIX, CHORUS, FLANGER, RETRIG, MORPH2, LATCH, the scale names, ...) |
| `host/sim.c` | stubs: `plat_lights`, `plat_lights_mid`, `plat_ticks24`, `plat_uid` (fixed), multi-object store, backup hooks; script commands `long BUTTON`, `turn ENC N FAST` |

---

## 10. Memory budget

The v1 device build reports image 128,112 B; RAM `.data+.bss` 43,576 of 98,304 B; pool 164,952 of 344,064 B. The
pool today = canvas 78,720 (240×164×2) + delay 65,536 + `fz_raw` 4,096 + `fz_mip` 2×8,168 = ~164.7 KB.

As re-planned for four different engines (Appendix E, section 8). The pre-P7 build's pool is 201,736 B: the canvas,
one FRACTAL slot (81,728), `fz_raw`, its delay and chorus.

| Pool item (P7) | Bytes |
| --- | --- |
| canvas (unchanged) | 78,720 |
| FRACTAL (slot 1 only): OSC1 and OSC2, 4 table buffers each (live, fading, building, spare) 8 × 8,168 | 65,344 |
| FRACTAL: unfolded OSC1/OSC2 values 2 × 4,096, the small windows' 4 × 1,024, its LFO tables 4 × 1,024 | 16,384 |
| `fz_raw` (shared: the full rebuild's build buffer) | 4,096 |
| slots 2–4: each slot's 2 LFO windows (tables double buffered 4,096 + unfolded 2,048) | 18,432 |
| STRING: the EXCITE window (256-point table double buffered + unfolded) | 3,072 |
| STRING: 6 voices' string lines, 1,024 floats each (down to 43 Hz) | 24,576 |
| CHAOS: the orbit trace for EDIT1 (256 × x/y) and the bifurcation picture for EDIT2 (240 × 32 bytes) | 9,728 |
| DRUMS: the GROOVE window (unfolded 1,024 + table 1,024) | 2,048 |
| delays: slot 1 16,384 int16 (743 ms, as now); slots 2–4 8,192 each (371 ms) | 81,920 |
| chorus: 4 × 1,024 floats | 16,384 |
| **total** | **320,704 of 344,064** (~23 KB spare) |

The "Before P7" memory note (OSC2 would cost 36.8 KB a slot four times over) no longer applies: only slot 1 runs
FRACTAL. If the pool is short: the CHAOS picture as 1 bit a point (saves 5.8 KB), the string lines as int16 (12 KB),
shorter delays in slots 2–4.

**As built in P7c + P7d**: RAM 93,996 B (4,308 left), pool 334,680 B (9,384 left). The CHAOS pictures took 2.9 KB,
not 9.7 KB: the orbit ring as int16 (1 KB, RAM) and the bifurcation picture as a byte a peak, 8 a column (1,920 B,
pool); the GROOVE tone is single buffered (1 KB). The build's check wants 8,192 B of pool spare. **RAM is now the
limit**: before anything new, free RAM (the STRING lines as int16 frees 12,288 B; `draw_scope.b` and `scope_buf`
are 2 KB each).

**As built in P7b**: RAM 88,292 B (10,012 left), pool 331,096 B (12,968 left). The STRING lines (24,576) went to
RAM, as planned below; the EXCITE window (3 KB) to the pool. **So the CHAOS pictures (9,728 B) no longer fit RAM as
floats**: make the bifurcation picture 1 bit a point (3,968 B in all), or the STRING lines int16 (frees 12,288 B of
RAM), before P7c.

**As built in P7a** the pool is 327,928 B: canvas 78,720, delays 81,920, `fz_mip` 65,408, the four slot records
40,176 (in the pool, not RAM, so RAM fell to 59,452 B), chorus 16,384, the slots' LFO tables `fz_lfo` 16,384 and the
small windows' unfolded values `fz_sunf` 16,384, `fz_unf` 8,192, `fz_raw` 4,096. **16,136 B of pool are left**, not
the ~23 KB the table above expects after all four engines, because the slot records took 40 KB of it. RAM has 38,852 B
free, so the new engines' buffers go to RAM: the STRING lines (24,576, or 12,288 as int16) and the CHAOS pictures
(9,728, or 3,968 with the picture as 1 bit a point) fit there; the small EXCITE and GROOVE windows (5 KB) fit in the
pool. If RAM gets tight later: DRUMS' ARP and SEQ windows (2 KB of `fz_sunf`, and their build state in its slot record) are never used.

RAM (`.data+.bss`, 62,348 B before P7) grows by about:

- the slots' working copies: 4 × `slot_t`. Today's `slot_t` holds 6 windows and their `fr_ctx_t` contexts (~6–7 KB);
  slots 2–4 need only their own windows (2–3), so give `slot_t` the windows by engine (or move the contexts to the
  pool) rather than 4 × the FRACTAL layout
- the name table: 1.2 KB
- voices: up to 16 × ~200 B
- the window contexts: 4 × 5 × `fr_ctx_t`

`fr_ctx_t` is ~0.9 KB (`amp[33]`, `mul[33]`, `ramp[160]`), so 20 contexts ≈ 18 KB (v1 has 4). Move the contexts to the pool, or share one
`ramp` table per function, if RAM gets tight. The bank scratch buffer (3,840 B) can be the backup buffer
(`APP_BACKUP_BUF`, read `device/backup.c`).

After every phase, record the build's reported numbers in section 13's log. If the pool is short:

1. shorten the delay (12,288 samples = 557 ms, saving 32 KB), or keep the small windows' caches as int16 scaled by
   their height (saving 8 KB)
2. use int16 for the chorus
3. share one delay among the slots as a send (this changes what a preset holds, so ask the owner first)

---

## 11. CPU budget: measure first

There is **no device measurement yet**. The host's "0.005 ms a block" means nothing for the FM-1. The budget is one
256-frame block in 5.8 ms (44.1 kHz).

1. **Phase 0 adds a load meter**: `plat_ticks24()` at the start and end of `app_render`, smoothed peak and average as a
   percentage of 5.8 ms. GLO2 shows it in the header's second row as `CPU 23% (31)` while GLO2 is open.
2. Ask the owner to install that build, play 8 notes on the busiest preset (Riemann, DETAIL 10, delay on) and report
   the number (done: 43 % peak after P3+P4, one slot). Then the same with each engine (P7b–P7d) and all four together
   (P7e).
3. **Rough expectations** (to be replaced by the measurement):
   - A voice (table read with a 2-level blend + SVF + 2 ADSR + matrix at control rate) is ~60–90 cycles a sample.
   - 16 voices ≈ 42–64 M cycles/s of 360 M (12–18 %).
   - 4 × (delay + chorus) ≈ 8 M (2 %).
   - The crossfades double table reads for one chunk now and then.
   - The fractal table builds run in the main loop, not the render, but they compete for the same core. The worst
     functions (Riemann with many terms, 2-D at high DETAIL) at 4 slots under T-class modulation are the real risk.
4. **If the render goes over ~70 %**: lower `SYN_VOICES`, drop LOW24, or turn on fm1-base's **second core** (`cpu2 =
   true`, `docs/SECOND-CORE.md` in fm1-base: each block hands one job to core 2, as LOOM-8 renders half its voices
   there). With four different engines the natural split is FRACTAL (slot 1, the heaviest) on core 1 and STRING,
   CHAOS and DRUMS on core 2. `app_overload` (v1: `synth_shed`) stays as the last resort.
   Rough P7 guesses, scaled from FRACTAL's measured 43 % for 8 voices: STRING 6 voices ~6 %, CHAOS 4 voices
   (2× oversampled) ~12 %, DRUMS 8 voices ~8 %, three more delays and choruses ~6 %. All four busy: ~75 %, so plan
   for the second core.
5. **The X/Y fast paths** cost a finish plus a mip build per window per frame: roughly 50–100 k cycles for an OSC
   table. At 60 frames × 4 slots that is up to ~7 % of the core. If the measurement says it's too much, run the fast
   paths at 30 Hz. The crossfade keeps that smooth.
6. **If the screen gets slow** (table builds starve the UI): cap the job slice at 4 ms a frame and prioritise the
   edited slot's tables.

---

## 12. Open questions (defaults are used until the owner answers)

| # | Question | Default in this plan |
| --- | --- | --- |
| Q1 | The owner's page list has one ARP and one SEQ page. Their settings need pages too. | ARP SET and SEQ SET added after each window page |
| Q2 | What should HOME's four knobs do? | LEVEL, PAN, OCTAVE, GLIDE |
| Q3 | Are TEMPO, SWING and THEME per preset or global? | Global (one clock for 4 slots) |
| Q4 | "seq1, seq2" as modulators: two sources from one sequencer, or two sequencers? | SEQ1 = the step's curve value, SEQ2 = the step's accent |
| Q5 | ARP: does a note play at every step, or only when the nearest note changes? | Both, in ARP MODE (FRACTAL, FRAC CHG), beside UP .. RANDOM. FRACTAL by default. |
| Q6 | Re-roll factory presets 1–32 later? | Hold SAVE at power-on, then SAVE to confirm (built before P7) |
| Q7 | Fine adjustment now that SEL is the matrix | Encoder acceleration |
| Q8 | MORPH/DETAIL/EDGE for the LFO/ARP/SEQ windows | A long EDIT on their page opens EDIT1/EDIT2 for them; a short EDIT always opens OSC1 (the owner's bug report, Appendix D) |
| Q9 | Long press for HOME, SAVE and EDIT | HOME: all notes off + stop. SAVE: quick save. EDIT (on EDIT1/EDIT2): RANDOMIZE (section 6.12). |
| Q10 | Effects per slot or shared? | Per slot (memory in section 10); slots 2–4 have 371 ms delays to fit |
| Q11 | MIDI channels | Channels 1–4 → slots 1–4, other channels → the edited slot |
| Q12 | Changing preset with unsaved edits | A warning on the first turn, then discard |
| Q13 | RANDOMIZE: every control value of the slot, or only the waveform being edited? | The sound only (owner, Appendix D): not the ARP, SEQ, scale or recorded steps. One UNDO. |
| Q14 | The four slot colours: which, and can the user change them? | Slot 1 its THEME (CYAN), then GREEN, AMBER, RED by default; THEME on GLO2 changes the edited slot's colour, never to one another slot has. |
| Q15 | Is each slot's engine fixed, or can a slot be switched to another engine? | Fixed (Appendix E): 1 FRACTAL, 2 STRING, 3 CHAOS, 4 DRUMS (the owner's order, 2026-12-07). ALGO picks the engine to play. |
| Q16 | The "novel and interesting" fourth engine | CHAOS: strange-attractor oscillators kept in tune, the bifurcation parameter as the timbre control (section 8.5). The alternative: AUTOMATON, a 1-D cellular automaton (rule 90's Sierpiński rows and others) whose rows are the waveform, one generation every few periods. |
| Q17 | Presets for the new engines | 16 each (4 bank objects): 8 named factory sounds and 8 INIT; FRACTAL keeps its 64 |
| Q18 | How the keys play and program the drums | Keys 1–8 play the 8 tracks; armed and stopped, 16 keys are the selected track's steps (OCT+ for 17–32), their LEDs the pattern (section 8.6) |
| Q19 | (Appendix M) How tap tempo is played | SEQ taps on GLO1 and GLO5 (M.3); not hold HOME + SEQ, whose slow first tap would stop everything |
| Q20 | (Appendix M) What MIDI Start starts in FOLLOW | Every slot whose sequence PLAY turned on; Stop stops them and leaves them on (M.1) |
| Q21 | (Appendix M) Where the reverb's memory comes from if 7.7 KB of pool is too much | Halve slot 1's delay line to 371 ms, only with the owner's say (M.5) |

---

## 13. Phases and checklist

Each phase ends with:

- `host/run.sh` passing, with new tests for the phase
- the screenshots in `docs/img/` updated
- a device build with its memory numbers written in the log below
- a short "what to try" list for the owner, who installs it with M-Flasher and reports back

**Don't call anything tested on the device until the owner says so.** From phase 0 on, all new code is written per
slot (`slot_t`, `[NSLOTS]`), with `NSLOTS 1` until phase 7. That keeps phase 7 a switch rather than a rewrite.

- [x] **P0 Foundations** (no visible change apart from the CPU meter): done 2026-12-05. The owner installed it:
  **maximum CPU 30 %, XRUNS 0, SHED 0** on the FM-1
  - [x] the parameter registry (`app/params.[ch]`, included by `app.c`: the unity build compiles `app.c` alone)
    replacing `P_*`/`PD[]`. IDs 0..34 = v1's enum, so the stored "FRC1" object loads unchanged. Each entry has its
    page, random range, modulation class and scope (TEMPO, SWING, THEME are `SC_GLOBAL`, kept in `glob[]`).
  - [x] `slot_t` (app: values, views, window state) and per-slot engine state (`syn_par[]`, `syn_pat[]`, `syn_st[]`,
    the render's private `slot_state_t ss[]`) with `NSLOTS 1` (in `synth.h`). One clock `syn_clk` (tempo, swing).
    Voices are a shared pool, each with a slot, a per-slot VOICES limit. Events carry a slot (bits 24–25). MIDI
    channel n → slot n, other channels → the edited slot; MIDI out on the slot's channel. Every v1 recording and
    screenshot is byte-identical (only the GLO page gains the meter line).
  - [x] the CPU meter (section 11): built; the owner reported a peak of 30 %, no xruns, no shed voices. For now it is on the **GLO page**, under the keyboard: `CPU 23% (31)
    XRUNS 0 SHED 0` (average, the peak of the last second, missed audio blocks, voices the render shed). It moves to
    GLO2's header in phase 1. **The owner reports a number.** (fm1-base also has `plat_cpu_pct()`, its own load
    figure, if a cross-check is wanted.)
  - [x] host stubs: `plat_lights`, `plat_lights_mid`, `plat_play_red`, `plat_ticks24`, `plat_xruns`,
    `plat_chip_uid`/`plat_dev_id` (there is no `plat_uid`: see section 5.3), a 32-object store of `PLAT_STORE_MAX`
    bytes. Script commands `long NAME` (600 ms), `enc NAME D fast|slow`; checks `lit_/dim_/mid_NAME`, `red`,
    `store_N`, `saves_N`, `pN` (registry value N), `registry`, `nslots`, `slot`, `cpu_meter`. Test
    `host/tests/5_foundations.txt`.
- [x] **P1 Navigation**: done 2026-12-05. The owner installed it: "all working well"
  - [x] the 21-page ring (pages not built yet show "COMING IN V2" and their phase), SELECT = ring, K1–K4 = footer.
    Controls not built yet show "--" and say "COMING IN V2" when turned. Until their v2 controls exist, some v1
    controls keep a place: **FX1 K4 = FLT ENV** (TYPE in P3), **ARP SET K4 = OCTAVES** (TRIGGER in P5), **LFO1 SET
    K3/K4 = DEPTH/DEST** (RETRIG/PHASE in P3; routing moves to the matrix in P4). HOME shows the preset number and
    name and the oscillator's waveform (the scope replaces it in P6). EDIT follows the window from the window pages
    **and** their SET pages; from anywhere else (and through the ring) it edits the oscillator.
  - [x] short/long press (`LONG_MS` 500, fires once while held; PLAY/OCT act on press; EDIT has no long press until
    P2's RANDOMIZE), LED states (section 4.2: lit page button, PLAY green while running / red while armed, SAVE while
    dirty, dim = function on, keys lit for the edited slot and mid for the others), encoder acceleration (×1/×4/×16 at
    ≥70/<70/<30 ms per detent; several detents in one read count as fast; the registry's `coarse` is now the cap on
    the multiplier). SEL-fine removed. Window fields per slow detent: ZOOM ¼ octave (cap ×4), X 1/256 window (×16),
    Y 1/64 height or 1/256 width (×16), MORPH 1 (×4), DETAIL/FUNCTION/EDGE one step. P3's finer view refines these.
  - [x] the header (section 3.3): slot·preset name `*`, key and tempo (dim with the scale off), ▶ while the transport
    runs, a dot per slot in its colour (lit while it sounds); the second row shows a message, the value just turned
    (1.5 s, large), or the page. The CPU meter moved to GLO2 (header and main area).
  - [x] a theme per slot (section 8.8), with `NSLOTS 1`: slot 1's colour is THEME; THEME on GLO2 skips colours other
    slots use.
  - New registry values (IDs 35–45): the 10 on/off states of section 4.1 and LATCH. With LATCH on, the ARP latches
    (v1's ARP LATCH); P3 extends LATCH to plain keys. ARP on/off replaces v1's ARP MODE (ID 16, now read only when a
    v1 sound loads). Built effects: ARP, SEQ (the transport runs for every slot; a slot's SEQ plays only when on),
    filter bypass, delay on/off, LFO1 on/off (depth 0), scale on/off (CHROMATIC). Stored but no effect yet: chorus,
    matrix, ENV2, LFO2.
  - The settings object grew: "FRC1" now stores `nparam` values (v1: 35), so v1's object loads (its ARP mode becomes
    ARP on + LATCH; SEQ and delay on, as v1 always had them; the header names it "V1 SOUND"). Until P2's presets the
    name is "INIT" (nothing stored) or "SAVED SOUND", and the preset number is 01. Record arm is a state and a red
    PLAY LED only; recording is P5.
- [x] **P2 Presets**: done 2026-12-05. The owner installed it: "all phase 2 tests have passed"
  - [x] `preset_t` (`app/presets.[ch]`, 740 bytes: magic "FRP1", version 1, nvals, name, 256 values by ID, 5 windows
    of 20 bytes, 8 matrix rows, 32 recorded steps, FNV-1a CRC), 16 bank objects `OBJ_BANK0..+15` at
    0xBC000..0xDBFFF (a bank: "FRB1", 2,968 bytes), the name table (`pre_names[64][18]`, read at boot), PRESET (the
    header shows the target dim; it loads 300 ms after the last detent), the unsaved warning ("UNSAVED TURN AGAIN",
    2 s)
  - [x] first-run generation: when no bank loads, `app_init` draws presets 1–4 into the slots and `app_ui_init`
    writes the 16 banks under "MAKING PRESETS" (sound and interrupts on, sliced erase). xorshift32 seeded from
    `plat_ticks24()` at boot, the panel calibration object and `plat_chip_uid()` if there is one (the harness: a fixed
    seed). 32 pun names, random ranges, 2–4 curated rows, `MTX_ON`, scale from the 7, ARP 25 %, SEQ 20 %, delay 50 %.
    The first run never runs over banks that exist.
  - [x] the v1 migration: an "FRC1" object (v1's, or phases 0–1's) loads into slot 1, dirty, on **preset 33** (an INIT,
    so a quick save doesn't overwrite a factory preset), and the header says "V1 SOUND IN SLOT 1 / SAVE TO KEEP".
    **FRC1 stays in the store until that sound is saved or another preset replaces it in slot 1**, then "FRC2" is
    written (a safer order than the plan's "then write FRC2": a power cut before saving loses nothing).
  - [x] "FRC2" settings: the globals by ID, the 4 slots' presets and colours, the edited slot, `banks_made`. Written
    2 s after a global, PRESET or ALGO change (not at every detent), and at once after a SAVE.
  - [x] **RANDOMIZE** (section 6.12): long EDIT on EDIT1/EDIT2 (elsewhere EDIT keeps no long press), `pre_randomize`
    (the first run's draw), reseeded from `plat_ticks24()`; LEVEL, VOICES, the name, the recorded steps, values
    without a random range and the globals kept. One UNDO: a long EDIT within 3 s ("RANDOMIZED / HOLD EDIT: UNDO").
  - [x] the SAVE page (K1 SLOT, K2 CURSOR, K3 LETTER, K4 right a space in / left the letter out; the name as 18
    cells; "NOW IN 07: ..." what will be overwritten; SAVE writes, any page button leaves), quick save (long SAVE,
    over the slot's own preset), `FM1B_ERASE_SLICED 1`, `backup = true` (`APP_BACKUP_OBJS` = settings + 16 banks,
    magic "FRCB", the bank buffer `fz_io` lent as `APP_BACKUP_BUF`; the `app_backup_*` hooks: a restore waits for the
    transport to stop)
  - New registry entries (IDs 46–91), so the factory matrix rows have destinations now: LEVEL, PAN, GLIDE (stored, no
    effect until phase 3), the virtual PITCH, AMP, WARP (`SC_VIRT`), and 8 values for each of the 5 windows (`SC_VIEW`,
    `P_WIN(w, f)`; their ranges are placeholders for phases 3–4). Values that phase 3 adds (chorus, ENV2, LFO2) take
    their defaults in the factory presets already made.
  - Host harness fix: `cv_line` in `host/sim.c` could miss a line's end and loop forever (the device's `gfx.c` was
    right); a factory preset's envelope found it.
- [x] **P3 Sound pages**: done 2026-12-05 with P4. The owner installed it: **CPU peak 43 %, XRUNS 0, SHED 0** (up from
  P0's 30 %: chorus, ENV2, the matrix, the table crossfade), and "all phase 3 and 4 tests passed", except that **LFO1 →
  OSC:X at about +30 % sounded glitchy**. Fixed afterwards (see "The X-sweep glitch" under P4); the fix waits for the
  owner's ear.
  - [x] FX1 filter types (+ bypass), FX2 delay int16 at 22 kHz + SYNC, FX3 chorus/flanger (stereo output)
  - [x] ENV2, LFO2, LFO SET (RATE, SYNC, RETRIG, PHASE)
  - [x] EDIT1/EDIT2 with context, MORPH2 for all 8 functions (blended integer choices)
  - [x] **finer waveform editing** (section 6.11): v2's 20-byte `fr_view_t`, zoom 1/16 octave, MORPH/MORPH2 0–1000,
    fractional DETAIL, the finest steps per detent, the footer's finer readouts, the v1 migration
  - [x] the **re-finish and slide rebuild paths** with cached unfolded values, the normalisation held while moving, the
    rebuild policy, the edited slot first
  - [x] GLO1/GLO2, 40 scales, LATCH, scale on/off, HOME LEVEL/PAN/OCTAVE/GLIDE
  - As built:
    - **FX1**: TYPE LOW/HIGH/BAND/NOTCH/PEAK/LOW24 from the same SVF per voice (LOW24: two in series). FLT ENV's knob
      is gone (it is a matrix row now). DRIVE stays where v1 had it, on the slot's sum before the delay (the plan's
      "before the filter, as now" was wrong about v1).
    - **FX2**: TIME 10–737 ms (`P_DTIME` 0..202). SYNC divisions are the clock's, 1/2 to 1/32 with triplets
      (`P_DDIV`, no dotted ones). A division longer than 737 ms is halved until it fits; the footer marks it "HALF" or
      "QTR" (the fonts have no ½) and the main area says "HALVED TO FIT".
    - **FX3**: as section 6.3. v1's voices were already spread ±0.25 across L/R, so the output was not quite mono
      before; the chorus taps widen it further (host test: the L/R correlation falls from 1.0 to about 0.96).
    - **ENV2**: per voice, a matrix source only. **LFO2**: its own window (`V_LFO2`) and table. LFO RETRIG and PHASE
      (5° steps) as section 6.5.
    - **HOME**: LEVEL (80 = unity, as v1's level), PAN, OCTAVE, GLIDE (0 shows OFF).
    - **Windows**: the knob steps are those of section 6.11 (a fast spin is ×16). The footer shows ZOOM as 2^3.25, X
      with 4 decimals, Y as a percentage of the height (2-D: the imaginary part), MORPH/MORPH2 and DETAIL with one
      decimal.
    - **Rebuild paths**: every window keeps its unfolded values (`fz_unf`, `fz_sunf`). Re-finish covers Y and EDGE of
      a 1-D function; a slide covers X by whole samples (1-D, or 2-D with no tilt); a modulated X snaps to whole
      samples and a full build at the exact X follows 500 ms after it stops. A slow X detent is one sample of the
      1024-point oscillator; on the 256-point LFO/ARP/SEQ windows it is a quarter sample, so those take a full build
      (256 points, in one frame). The oscillator keeps 3 table buffers per slot and only writes one the render no
      longer reads (`syn_osc_uses`); every swap was crossfaded per voice over one chunk (now longer: see P4's "The
      X-sweep glitch").
    - **Presets** became version 2: a phase-2 preset is upgraded as it is read (`pre_upgrade`): its 16-byte windows
      converted, and v1's LFO DEPTH/DEST and FLT ENV turned into matrix rows (section 7.5), so phase-2 sounds keep
      their LFO and filter envelope. An "FRC1" sound converts the same way.
    - The footer's "~" mark for a stepping window is not built.
- [x] **P4 Matrix**: done with P3 (above). The owner: all tests passed but the X sweep (fixed, below).
  - [x] sources, destinations (registry `cls`), V and S evaluation in the render, T evaluation in the main loop with
    table crossfades. All 40 waveform values (8 per window × 5 windows) are destinations. X and Y go through the
    fast paths at 60 Hz.
  - [x] the MATRIX page, the default rows (section 7.5)
  - As built:
    - **86 destinations** in page order: VOICE (PITCH, AMP, WARP), OSC, LFO1, LFO2, ARP, SEQ, REC, FX1, FX2, FX3,
      ENV1, ENV2, HOME, GLO1, then the 8 row depths. A synced division is moved through its RATE or TIME (in
      octaves), so the divisions themselves aren't listed. K3 stops at both ends (no wrap); a fast spin moves 4.
    - **Units at 100 %**: PITCH 24 semitones, CUTOFF 10 octaves, envelope times and GLIDE 12.1 octaves, LFO rates
      8.7 octaves, chorus rate 7.3 octaves, delay TIME 0.73 s, REPEAT 0.95, the 0–1 values (RESO, SUSTAIN, DRIVE,
      MIX, DEPTH, AMP, PAN) 1, LEVEL 1.25, the LFO phases one turn, the gates 0.95, a row's depth 1 (rows modulate
      rows one level deep, from their base depths). The main loop's values (TYPE, SCALE, ROOT, ARP/SEQ steps, rates,
      density, range) move by their whole range at 100 %. Windows: ZOOM 24 octaves, X one window, Y two heights
      (2-D: one window width), DETAIL, MORPH, MORPH2, EDGE and FUNCTION their whole range.
    - The MATRIX page: K1 ROW, K2 SOURCE, K3 DEST (the footer's label names the page, "TO FX1", and the cell the
      value), K4 DEPTH; 8 rows with each row's amount now as a bar. A modulated footer value shows a bar of its offset
      (section 3.2).
    - PRESS: the hardest-pressed held key of the edited slot (`touch_pressure`), or MIDI channel pressure on the
      slot's channel; one value per slot, not per voice.
    - **The X-sweep glitch** (owner: LFO1 → OSC:X at +30 % "sounded glitchy"). A modulated X slides the oscillator
      table by whole samples once a frame, and the swap was a 32-sample crossfade, so the waveform stood still and then
      jumped 60 times a second: a zipper (the host measure: each period against the last, largest +1.4 dB, its 60 Hz
      part 14× the median). A long plain crossfade made it worse in another way: two tables offset in phase cancel
      each other's high harmonics in the middle of the fade, a 60 Hz flutter. **The fix, the gliding table fade**:
      - every table carries a phase tag after its data (`mip[SYN_MIP_TAG]`, turns). A slide by *k* samples adds *k*/1024
        to the slot's tag (`osc_tag`); full builds and re-finishes keep it.
      - the render fades from the old table to the new over 1.1× the smoothed time between publications (+16 samples,
        2.9–46 ms, whole chunks), so the glide never stops between frames; a table published meanwhile waits.
      - during the fade both tables are read at matching places: the old at *p* + *w*·*s*, the new at *p* − (1 − *w*)·*s*
        (*s* the shift between their tags, *w* the fade's weight), so only the *k* new samples at the window's seam
        really crossfade and the waveform moves continuously.
      - a 4th table buffer per slot (`NMIP`, +8 KB pool), so the main loop can still publish every frame while one
        table waits for the fade.
      - host check `x_no_zipper` in `fx_check.py`: largest change in a period −5.2 dB (was +1.4), frame-rate part
        1.8× (was 14×). FUNCTION, EDGE and other full builds also fade longer now (no glide: their tags don't move).
      - CPU: while a window moves, every voice reads two tables all the time (before: one chunk per swap). The owner's
        43 % peak was measured before this.
- New registry values (IDs 92–117): FTYPE, DSYNC, DDIV, CTYPE, CRATE, CDEPTH, CMIX, E2A–E2R, LRETRIG, LPHASE, L2RATE,
  L2SYNC, L2DIV, L2RETRIG, L2PHASE, and the 8 row depths as destinations (`SC_ROW`). Host tests `9_fx.txt` and
  `10_matrix.txt`, measured by `host/fx_check.py`; the harness gained `atleast`/`atmost` checks and key pressure
  (`key K down VEL PRESS`).
- [ ] **P5 ARP and REC**: built 2026-12-05 with P6, host tests pass, device build ok. Waiting for the owner's report.
  - [x] nearest-note ARP from pressed notes, note lines and labels, TRIGGER
  - [x] the record overlay, arm, real-time and step recording, the REC page
  - As built:
    - **ARP**: the pool is the held (or latched) notes, low to high, no octaves; step *j* plays
      `held[mus_arp_index(v, n)]`. ARP SET K4 is **TRIGGER** (new registry value `P_ATRIG`, ID 118, STEP by default,
      no random range, so the factory draw is unchanged); OCTAVES (`P_AOCT`, ID 2) stays in the registry, unused.
      **CHANGE**: the same nearest note as the last one is not played again; if it still sounds (GATE near 100 %) its
      gate is lengthened by the step, so it is held on; otherwise the step is silent.
    - **ARP page**: a line per pool note at `-1 + (2i + 1)/n`, named at the left (C4, E4 ...), dotted; the note
      playing is a solid white line with a white name; each step's bar on its nearest line, the curve's dot, and a
      white playhead. With nothing held: "HOLD NOTES TO PLAY THEM". The render reports the pool (`syn_st.held`,
      `arp_note`).
    - **REC data**: `rec[32]` in the preset (since P2) is published to the render as `syn_pat.rec_note/rec_vel`
      (`rec_publish`, also from `slot_apply`). A recorded step plays its note at its velocity with the SEQ gate; a REST
      step is silent; GEN plays the fractal's note. Notes 0 and 1 (C-1, C#-1) can't be recorded (0 and 1 mean GEN
      and REST). With KEYS = TRANSPOSE, recorded notes move as section 6.10 says (`rec_shift`).
    - **Arm** (long REC): PLAY lit as before, the REC page draws a red square and "REC" or "STEP REC", the header
      says "ARMED". While armed the edited slot's keys always sound (`rec_live`: never transpose).
    - **Real time** (armed, transport running): a key in the first 60 % of a step (`REC_LATE`, from the render's
      `seq_pos`) writes that step, later the next one, and the next step then passes silently once (`EV_REC_SKIP`),
      since the key is already sounding. **Step** (armed, stopped): the key writes the cursor's step and the cursor
      moves on, wrapping at STEPS.
    - **REC page**: K1 STEP (the cursor, wraps), K2 NOTE (GEN → REST → the fractal's note at that step, then by
      semitones; a fast spin moves octaves; down past the lowest note: REST, then GEN), K3 GATE, K4 KEYS. The bars:
      generated steps grey, recorded ones bright, recorded rests a gap, a white box at the cursor, and "STEP 4: E4" at
      the top. REC on the REC page: "PRESS AGAIN TO CLEAR", a second press within 2 s clears (or "NOTHING RECORDED").
    - The SEQ page draws the recorded steps too (they are what plays).
    - Changed before P7 by the owner's fourth request (Appendix E, section 6.10): REC arms with a press and its light
      follows, a long REC clears to rests, SUSTAIN steps, the SEQ FUNCTION RECORD. The double-press clear is gone.
- [ ] **P6 HOME scope** (the tap, the trigger, drawing): built 2026-12-05 with P5, waiting for the owner's report.
  - As built: `app_render` writes (L + R) / 2 at 16 bits into a 1,024-sample ring (`scope_buf`, `scope_w`). Each
    HOME frame (30 a second) copies it. With a note sounding in the edited slot, the trace is 2 periods of its last
    note (1 if 2 don't fit; none, free running, below about 43 Hz), starting at the steepest rising zero crossing in
    the last period that leaves room for them, so a held note stands still (host: under 1.5 rows of movement between
    frames). Otherwise 10 ms, free running. A min/max line per column in the theme colour over a dotted centre line,
    scaled to the recent peak (it falls back slowly, with a floor of 1/64 of full scale so silence stays flat). The
    note's name (or "10 MS") at the top right. It replaces HOME's oscillator waveform, which is on the EDIT pages.
- [ ] **Before P7: the owner's third request** (Appendix D): built 2026-12-07, host tests pass, device build ok.
  Waiting for the owner's report.
  - [x] a second oscillator (OSC2), edited on two new pages EDIT3/EDIT4, mixed into OSC1 on a new MIX page
  - [x] basic shapes in every window's FUNCTION list: SINE, TRIANGLE, SAW, SQUARE, STAIRS, NOISE
  - [x] ARP order modes: UP, DOWN, UP-DOWN, CONVERGE, DIVERGE, RANDOM beside the fractal ones
  - [x] the EDIT key bug (from the LFO or ARP page the oscillator didn't show)
  - [x] names of 16 letters at most, larger fonts, footer indicators of the modulated values
  - [x] factory presets with 1–2 matrix rows; RANDOMIZE changes the sound only
  - As built:
    - **OSC2** is a whole second window (`V_OSC2`, the stored window `PW_OSC2`, registry IDs 119–126 on page "OSC2"),
      built by the same sliced jobs, with its own 4 mip buffers, phase tag and gliding fade. Its view is stored in the
      preset's spare value room (`val[PRE_V2..]`, `PRE_VERSION` 3), so the bank layout and size are unchanged; older
      presets give OSC2 the default SAW, and MIX 0 keeps them sounding as before.
    - **MIX page** (EDIT group, after EDIT4): K1 **MIX** 0–100 % (OSC2's share, a matrix destination `MD_MIX`),
      K2 **MODE** MIX / RING / PM, K3 **PITCH** −24..+24 semitones (destination `MD_PITCH2`), K4 **DETUNE** ±50
      cents (IDs 127–130). MIX crossfades, RING multiplies OSC1 by (1 − mix + mix·OSC2), PM bends OSC1's phase by
      mix·0.7·OSC2. OSC2 is read only when MIX is above 0.05 %, so a preset without it costs no CPU. The page draws
      both windows small and, below, one period of the voice's wave as the mode combines them, OSC2 at its pitch.
    - **The EDIT group** is EDIT1, EDIT2 (OSC1), EDIT3, EDIT4 (OSC2), MIX: 24 pages in the ring (GLO1 is 22, GLO2 23).
    - **Basic shapes** (`FR_SINE .. FR_NOISE` after the 8 fractals, `fr_is_basic`): MORPH and MORPH2 take the shape's
      own names in the footer (`fr_morph_name`): SINE BEND (phase distortion), TRIANGLE SKEW, SAW SYNC (×1–×8, hard
      sync), SQUARE PWM (50 % to 3 %), STAIRS STEPS (2–16), NOISE RATE (4–256 random values a period, held, per voice
      in the render) and SEED; MORPH2 is FOLD (wavefolding) for the others. DETAIL shows "--". ZOOM, X, Y and EDGE work
      as for the fractals. LFOs may draw them too; the random draw gives OSC1 fractals only and OSC2 anything but NOISE.
    - **ARP MODE** (ARP SET K4, `P_AORDER`, ID 118, was TRIGGER): FRACTAL (the nearest note to the curve, every step;
      phase 5's STEP), FRAC CHG (phase 5's CHANGE), UP, DOWN, UP-DOWN, CONVERGE (outside in), DIVERGE (inside out),
      RANDOM (rarely the same note twice). The order modes step through the held notes (`mus_arp_order`, a count
      `arp_pos` since the ARP started); RATE, GATE, STEPS and swing still time the steps. The ARP page then shows a
      period of the order as bars on the note lines, the note playing white, and the curve dark.
    - **EDIT key**: a short EDIT always opens EDIT1 on OSC1 (it used to follow the LFO/ARP/SEQ window on screen and
      showed that window). A **long EDIT on an LFO, ARP or SEQ page** opens EDIT1 for that window, and EDIT then steps
      between its EDIT1 and EDIT2. A long EDIT on the EDIT pages is RANDOMIZE as before.
    - **Names**: at most 16 letters (`PRE_NAME_MAX`; the stored field is still 18). The SAVE page has 16 cells of
      14 px in the large font. Old factory names longer than 16 are renamed when read (`pre_name_fix`: MANDEL MADNESS,
      ATTRACTOR FACTOR ...), others cut.
    - **Clarity**: the footer drops "K1".."K4"; names in FONT_XS, values in FONT_M when they fit the 54 px cell (else
      FONT_B, then XS). Each cell has a track: where the value sits in its range; while the matrix moves it, the label
      turns the accent colour and the track shows the set value (white tick) and the value now (accent bar and block),
      redrawn 20 times a second. The MATRIX rows, the hints ("HOLD NOTES TO PLAY THEM", "ARP OFF: HOLD ARP") and the
      SAVE page use larger fonts; the header's scale and tempo are white.
    - **Factory presets and RANDOMIZE**: 1–2 matrix rows (was 2–4). RANDOMIZE (`pre_randomize(..., sound = 1)`)
      leaves ARP and SEQ alone: the ARP and SEQ pages' values and windows, ARP/SEQ on, SCALE, ROOT, LATCH and the
      recorded steps.
    - **Remaking the factory presets** (Q6): hold SAVE while powering on; the HOME page asks; SAVE remakes presets
      1–32 with this version's generator and a new seed (33–64 are kept), any other button keeps them. Slots on an
      unedited factory preset load the new sound. Needed to get the 1–2-row presets on an FM-1 that already has banks.
    - Host test `13_osc2.txt`. Existing tests updated: page numbers, the 5-page EDIT group, 96 matrix destinations,
      the basic shapes in FUNCTION's list, 2 rows in factory preset 1.
    - **Memory for P7**: OSC2 adds 36.8 KB of pool per slot (4 table buffers of 8,168 B + 4 KB of unfolded values).
      Four slots as built would need ~147 KB more pool than one, which does not fit (section 10). P7 must share table
      buffers between slots (one live table per oscillator per slot + a few shared spares) or give OSC2 2 buffers.
- [ ] **Before P7: the owner's fourth request** (Appendix E): built 2026-12-07, host tests pass, device build ok.
  Waiting for the owner's report.
  - [x] REC: a press arms (REC's light on), another disarms (light off); a long press makes every step a rest
  - [x] SUSTAIN steps beside GEN and REST: a note's length in steps
  - [x] the SEQ FUNCTION RECORD: any other function plays every step GEN, RECORD the last recorded or edited sequence
  - [x] phase 7 re-planned as four different engines (section 8)
  - As built:
    - **REC button**: a press arms and opens the REC page, or disarms (`rec_arm`); REC's LED is lit only while armed,
      also on its own page; PLAY no longer lights red. A long press (`rec_clear`) makes all 32 steps REST and FUNCTION
      RECORD, from any page.
    - **SUSTAIN** (`REC_TIE` 2; notes now from 3): the render (`seq_fire`) looks ahead from a note through the
      following SUSTAIN steps and starts it with their length plus GATE in the last; a SUSTAIN step itself does
      nothing; wrapping works. A key held while recording in real time writes SUSTAIN over the steps it was held
      through (`rec_release`). K2 NOTE on the REC page: GEN, REST, SUSTAIN, the fractal's note, then semitones.
    - **RECORD** (`P_SSRC`, ID 131, page "SEQ", no random range, so RANDOMIZE and the factory draw leave it): shown as
      the last entry of the SEQ window's FUNCTION (footer, header, the SEQ page's RECORD tag, the dark curve).
      `rec_publish` gives the render every step GEN unless it is set. Recording or editing a step with a window's
      function first takes the sequence (`rec_take`: all GEN, then RECORD). Presets stored before it: RECORD if they
      had recorded steps.
    - Drawing: SUSTAIN carries the bar before it on (white while it sounds), a dotted line after a rest; the SEQ page
      names the note playing for recorded steps too.
    - Host test `11_arp_rec.txt` rewritten for the new REC (SUSTAIN entry, held-key SUSTAIN, `seq_held10` 3.5 steps,
      FUNCTION RECORD and back); `6_ring` and `7_long` updated for the REC press. Status gained `seq_held` (the gate
      of the SEQ note last started, in steps) for the test.
- [ ] **P7a Engine framework** (section 8.2): built 2026-12-07, host tests pass, device build ok. Owner: ALGO changes
  the slot and its colour (after first installing the old firmware by mistake). The rest of the report to come.
  - [x] `NSLOTS 4`, each slot's engine fixed (1 FRACTAL, 2 STRING, 3 CHAOS, 4 DRUMS: the owner's order); ALGO; the
    header names the engine
  - [x] the synth's engine table; the slot render loop (engine → filter → chorus → delay → LEVEL/PAN → mix); slots 2–4
    as silent stubs. The per-engine voice arrays come with each engine (7b–7d).
  - [x] the page ring per engine; the engine's values (footer, matrix destinations, RANDOMIZE)
  - [x] presets per engine: `P_ENGINE`, bank objects 18–29 at 0xA4000..0xBBFFF, PRESET within the engine, backup.
    First-run banks and the remake are FRACTAL's only until each engine has factory sounds.
  - [x] keys and LATCH per slot, MIDI channels 1–4, a preset change in one slot leaves the others playing
  - [x] each slot's colour (section 8.8): ALGO switches the palette, THEME per slot, never two the same
  - [x] memory (slot_t windows by engine); test `14_slots`. The CPU meter is still one meter for the whole render.
  - As built:
    - **synth**: `SYN_ENGINE[NSLOTS]` = FRACTAL, STRING, CHAOS, DRUMS; `syn_engine_live(e)` (FRACTAL only so far):
      `voice_on` and `synth_render` skip a stub slot. Each slot has its own delay line: slot 1 16,384 int16 (743 ms,
      as before), slots 2–4 8,192 (`SYN_DLY_N2`, 368 ms; `syn_dly_max(s)` clamps TIME), one array
      `SYN_DLY_TOTAL`.
    - **slot records**: the oscillator windows' build state (`wrt_t`: the window, its context, its columns) is held
      for slot 1 only (`osc_rt[2]`); every slot keeps its 4 small windows (LFO1, LFO2, ARP, SEQ). `slot[NSLOTS]` is in
      the pool (10,044 B each). OSC tables and unfolded values exist once (`fz_mip[2]`, `fz_unf[2]`).
    - **registry**: `P_ENGINE` (ID 132, HOME, a list, per preset); `slot_sanitise` sets it to the slot's engine.
      `par_in_eng(id, e)`: the OSC, OSC2 and MIX pages and WARP are FRACTAL's; ARP, SEQ, REC, ENV1 and ENV2 are not
      DRUMS'. `dst_init(e)` builds the matrix's destination list for the edited slot's engine (on ALGO and at start).
    - **pages**: `pg_ok(p)`: a stub engine has no EDIT1/EDIT2 except while editing one of its windows (a long EDIT on
      an LFO, ARP or SEQ page, as on FRACTAL); DRUMS has no ARP to REC and no ENV pages. SELECT (`ring_step`) skips
      the rest. A button whose pages an engine lacks says "NOT IN THIS ENGINE"; EDIT on a stub says the engine comes
      in its phase ("STRING: PHASE 7B"), and a long EDIT there does not randomize.
    - **presets**: FRACTAL 64 (objects 2–17); STRING, CHAOS and DRUMS 16 each (objects 18–21, 22–25, 26–29).
      `bank_read` loads a preset stored for another engine as INIT. The names table covers all 112. PRESET, the SAVE
      page and quick save stay within the engine. Each slot's default is preset 1.
    - **HOME** on a stub: the preset, then "STRING: SOUND IN PHASE 7B" and "ALGO: ANOTHER SLOT" where the scope goes.
      The header's second row names the engine on HOME.
    - **ALGO** switches the palette and the matrix destinations, returns to HOME if the engine lacks the page, and
      says "SLOT n" and the engine's name.
- [ ] **P7b STRING** (section 8.4): built 2026-12-08, host tests pass, device build ok. Waiting for the owner's report
  and CPU reading.
  - [x] the voice (line, allpass tuning, DAMP, DECAY, STIFF), the EXCITE window and its jobs, POSITION, NOISE, BOW,
    BODY/SIZE/SPREAD
  - [x] the EDIT pages and the moving string; its factory sounds; test `16_string` and `host/string_check.py`
  - [x] the owner's request (2026-12-08): a strum for the ARP and the SEQ, on a fifth page (EDIT5 STRUM)
  - [ ] the owner's CPU reading
  - As built:
    - **voice** (`synth.c`, STRING section): lines for voices 0–5 only (`fz_str`, 6 × 1,024 floats, in RAM: the pool
      was full); a STRING slot picks voices below `slot_lim(s)` = 6. The loop: the line read one period after it was
      written, a 3-tap FIR low-pass [a, 1−2a, a] with a = 0.25·DAMP (lighter above 690 Hz, so high notes ring), two
      first-order allpasses for STIFF (c = −0.7·STIFF, halved until the period holds their delay), a first-order
      allpass for the fraction (its delay at the pitch subtracted once: `ap_delay`), gain 2^(−9.966·P/(SR·DECAY))
      over the filter's gain at the pitch, at most 0.99995. A voice stops (`sdead`) below 1e−9 when not bowed.
    - **pluck** (`str_pluck`): the line filled with the EXCITE window read at the period, combed in phase at
      POSITION (the window minus itself shifted by β of a period), NOISE added, the mean taken out (no DC rings
      round the loop); a fresh pluck warms the filter states up. Plucking a string that still rings adds to it
      (half the old, plus the new). The velocity scales the pluck, so the voice's gain is a flat 0.22.
    - **BOW**: DECAY shortened to DECAY/(1+8·BOW) while held, and (1−G)·BOW·(window + 0.15 noise) fed in each sample.
    - **BODY**: two band-passes per channel after the voices at f0 = 420·2^(−2.2·SIZE) Hz and 2.35·f0 (k = 0.35),
      out = in + 1.6·BODY·(their sum); SPREAD pans voices ±0.9 by voice number.
    - **app**: STRING's EDIT pages are `PG_STR[5]` through `pgp(p)` (EDIT1/EDIT2 on a long-EDIT window stay
      FRACTAL's); the EXCITE window is the preset's OSC window built at 256 points (`exc_rt`, `fz_exu`,
      `fz_exc[2]`) and published minus its mean (`syn_set_exc`). EDIT3 draws `syn_shape` (64 points of the newest
      voice's line, taken at the end of each render block). Matrix destinations: DECAY, DAMP, STIFF, BOW per voice;
      POSITION, NOISE, BODY, SIZE, SPREAD per slot.
    - **registry**: IDs 133–141 (DECAY `F_RING` 0.1–20 s, DAMP, POSITION, STIFF, NOISE, BOW, BODY, SIZE, SPREAD) and
      142–145 for the strum (STRUM `F_STRUM`: OFF, 2–60 ms; STROKE; CHORD; RING; no random range).
      `par_in_eng`/`pre_drawn`: EXCITE, STRING, BODY and STRUM are STRING's; the OSC page is FRACTAL's and
      STRING's.
    - **strum** (section 8.4): the synth keeps up to 6 strings still to come per slot (`pq`), started in
      `clock_chunk`; releasing a source (`release_src_note(s, src, −1)`) drops its strings not yet reached. An ARP
      step in a STRING slot with STRUM on strokes every held note (`strum`); a SEQ note with CHORD ≠ NOTE or STRUM
      on strokes its chord (`chord_notes`: the key's degrees +2, +4 (+6), a note outside the key or CHROMATIC
      major; POWER +7, +12).
    - **factory**: STRING presets 1–8 (MANDEL-LIN, KOCH GUITAR, CANTOR HARP, JULIA CELLO, TAKAGI KOTO, RIEMANN BELL,
      FERN DULCIMER, BOWED SHIP; KOCH GUITAR, CANTOR HARP and FERN DULCIMER strum), 9–16 INIT. Made on the first
      run of a store without STRING banks, and by the factory remake (SAVE at power-on: "FRACTAL 1-32, STRING 1-8").
      STRING's INIT: ENV1 attack 0, sustain 100, release 90; the filter open.
    - Fixed on the way: `sync_time` clamped every slot's synced delay to slot 1's length (`syn_dly_max(si)` now).
- [ ] **P7c CHAOS** (section 8.5): built 2026-12-08, host tests pass, device build ok. Waiting for the owner's report
  and CPU reading. As built:
    - **the systems** (`app/dsp/chaos.h`, header only: the render and the screen integrate the same flows): ROSSLER,
      LORENZ, THOMAS, HALVORSEN. CHAOS 0..1 maps to each one's bifurcation parameter, measured with RK4 (ROSSLER *c*
      2.2–6.5: period 2 at 3.5, 4 at 4.0, chaos past 4.3; LORENZ ρ 350→28 on a log scale; THOMAS *b* 0.30→0.19;
      HALVORSEN *a* 3.0→1.3); SHAPE the second parameter. P_CSYS 146 .. P_CDRIFT 153.
    - **the voice**: two midpoint (RK2) half-samples a sample into a 7-tap half-band filter, each half-sample cut into
      as many steps as keep RK2 stable (`ch_steps`: a step below 1.2 / the system's stiffest rate; ROSSLER's *z*
      equation is stiff as *x* passes far below *c*, so high notes and full CHAOS take 2–4 steps, not 1). A turn is
      timed where the section variable (ROSSLER *x*, LORENZ *z*, THOMAS and HALVORSEN *x − y*) rises through its
      running mean, not through 0; LOCK moves the step by 0.5 × LOCK of the error a turn. SYNC restores the seed every
      n turns. VIEW mixes two projections; a DC blocker, a peak follower to ±1 and FOLD (`sin(¼ · q · (1 + 4 FOLD))`,
      a soft round top at 0). The guard restarts from the seed on divergence or NaN. Polyphony 4.
    - **the seed** (where a slot's notes start: on the attractor at a turn's start) is worked out in the main loop
      when SYSTEM, CHAOS or SHAPE change (`chaos_seed`, 64 turns from the start or 16 from the last seed, 40 ms apart
      at most) and published double buffered (`syn_cseed`): a note-on does no settling in the audio interrupt. A
      first version settled 48 turns at note-on, in steps RK2 can't take at full CHAOS: NaN, and no turns timed.
    - **the screens**: EDIT1 the orbit (the newest voice's 256 points from the render, `syn_orbit`; no voice: a
      preview the main loop integrates into the same ring), fitted to the screen, the newer half lit. EDIT2 the
      bifurcation picture: 240 columns (CHAOS 0..1), each the last 8 peaks of p1 over 16 turns after 24 to settle,
      the orbit carried from column to column; worked out 3,072 steps a frame while the page is open, again when
      SYSTEM or SHAPE change; drawn to fit; the cursor at CHAOS. `fz_bif` 1,920 B of pool (8 peaks a column, not 16:
      the pool's headroom).
    - **factory**: CHAOS presets 1–8 (ROSSLER TONE, PERIOD DOUBLE, FEIGENBAUM with LFO1 on CHAOS, LORENZ WINGS,
      BUTTERFLY PAD, THOMAS CYCLE, HALVORSEN, STRANGE BELL with SYNC EVERY 4), 9–16 INIT (attack 2, sustain 80,
      release 60, cutoff 115). Each engine's missing banks are made at power-on, one by one (a bank saved in P7a is
      kept); the factory remake makes every new engine's 1–8 ("FRACTAL 1-32, OTHERS 1-8").
- [ ] **P7d DRUMS** (section 8.6): built 2026-12-08, host tests pass, device build ok. Waiting for the owner's report
  and CPU reading. As built:
    - **the voices**: `dv[8]`, one per track, outside the melodic pool. KICK (50 Hz, its pitch falling from 3.5–7.5×),
      SNARE, CLAP, C-HAT and O-HAT (six squares and noise, two high-passes at 3–7 kHz; C-HAT chokes O-HAT in 10 ms),
      TOM, PERC, FRACTAL (the GROOVE window as a tone at C4, pitched by the key). TUNE ±24 semitones, DECAY, TONE,
      LEVEL, PAN, DRIVE per track (P_DTUNE0 154 .. P_DDRV0 194 + 7). The bus: CUTOFF, RESO, the delay and chorus. A
      hit sends its General MIDI note on channel 10; channel 10 in plays slot 4. The hats were 35 dB too quiet at
      first: the one-poles took 2π·fc/SR as their step (`pole()` now).
    - **the pattern**: 2 bits a step in `rec[]` (8 tracks × 32), FUNCTION, DENSITY and ROTATE per track (P_DFUNC0 202,
      P_DDENS0 210, P_DROT0 218; NPARAM 226 of the 246 a preset holds before OSC2's window). GROOVE reads the SEQ
      window at the track's step, each track an eighth further on: a hit above 1 − 2 DENSITY, an accent well above.
      EUCLID: ⌊DENSITY × STEPS⌉ hits spread evenly, the first an accent. The main loop publishes what plays
      (`syn_drum[8][32]`); `drum_fire` plays a step's hits (accent 127, hit 90).
    - **pages**: EDIT1 KIT (8 pads lit as they sound, TUNE and DECAY bars), EDIT2 MIX (level bars, pans, DRIVE), SEQ
      the grid (GROOVE tracks' window behind their steps), SEQ SETTINGS (STEPS, RATE, FUNCTION, DENSITY), REC (TRACK,
      STEP, VALUE, ROTATE) with the cursor. The header names the track on the kit pages. No ARP or ENV pages.
    - **keys**: 1–8 the pads (velocity above 100 an accent when recorded), 9 and up the FRACTAL track pitched.
      Armed and stopped: keys 1–16 (OCT+ 17–32) the edited track's steps, OFF → HIT → ACCENT, the key LEDs show them.
      Armed and playing: a pad records on the step playing (or the next, late in it). Editing a generated track takes
      it (RECORD). A long REC clears every track to RECORD with no steps.
    - **factory**: DRUMS kits 1–8 (BASIC BEAT, BROKEN TAKAGI, EUCLID TRIBE, GROOVE ENGINE, LOW KOCH, SPARSE CANTOR,
      BOOM BAP, JULIA SHUFFLE in 12 steps), 9–16 INIT. DRUMS' INIT and kits have SEQ on, so **PLAY (one transport)
      starts slot 4's beat with the other slots**.
    - Not built: swing, SEQ1/SEQ2 as matrix sources for DRUMS (VEL and RAND are; the LFOs as everywhere).
- [ ] **P7e All four together**: a busy preset in every slot on the owner's FM-1 (CPU peak, XRUNS), the second core
  if over ~70 % (FRACTAL on core 1, the other three on core 2), the slots' levels balanced, the factory sounds of the
  new engines tuned by ear from the owner's report
    - **Host side done**: `19_together.txt` plays all four slots at once (sanitizers clean); `level_check.py` holds each
      engine's loudest 250 ms within 6 dB of the median (FRACTAL −31.4, STRING −27.3, CHAOS −28.9, DRUMS −25.7 dB)
      and the sum's peak under 0.95 (0.373). CHAOS's output scaled to 0.3 to match. Fixed: STRING read its write
      position from the voice union that CHAOS had used (now masked), a crash with both playing.
    - **Waits for the owner**: CPU peak and XRUNS with all four, the second core if needed, the factory sounds by ear.
- [x] **P8 Polish**: the README manual rewritten for v2, `words.tsv`, all screenshots, the fm1.toml site fields
  (author, repo, screenshot) so `firmware.json` is complete
    - Done: README (the four engines, the page ring and buttons, presets, MIDI), 47 words added, 17 screenshots in
      `docs/img/` (`screen.png` the site's), fm1.toml author/repo/install/screenshot and the v2 description.
    - Not done: `15_smooth.txt` (section 14) is not written yet.

- [ ] **P7f Appendix F: one layered engine in slots 1–3, more drum controls, 32 presets a slot**: built 2026-12-08,
  host tests pass (sanitizers clean), device build ok. Waiting for the owner's report and CPU reading. As built: see
  Appendix F. Tests changed with it: 6_ring (31 pages), 8_presets, 13_osc2 (the remake), 14_slots, 16_string (the
  layer pages, FEED, `st_layers`), 17_chaos (EDIT11/EDIT12 in slot 3), 18_drums (16 kits, SHAPE and COLOR, six
  recordings for `drum_check.py`), and every test that reached INIT as preset 33 (now 17).

- [ ] **P7g Appendix G: four identical oscillators, STRING and CHAOS as functions, ETCHSKETCH**: built 2026-12-08,
  host tests pass (sanitizers clean), device build ok. Waiting for the owner's report and, first, the CPU reading
  (Appendix F's attractor layer caused XRUNS and SHED). As built: see Appendix G. Tests changed with it: every test
  that counts pages (30 now; EDIT opens MIX1), 10_matrix (118 destinations), 13_osc2 (MIX1/MIX2), 16_string and
  17_chaos rewritten for the functions (`string_check.py`, `chaos_check.py`), 20_sketch new (the drawing, its save,
  an LFO skipping the live functions, an FRB2 bank converted).

- [ ] **P7h Appendix H: CPU, the speaker, DIST and COMP, SEL/EDIT pages, PLAY per slot, all presets drawn**: built
  2026-12-08, host tests pass, device build ok (every check). Waiting for the owner's report, CPU first (Appendix H's
  numbers: 88 % and SHED 14 with 8 notes in slot 1). As built: see Appendix H. Tests changed with it: every test that
  counts pages (34 now) or reached the oscillator pages with EDIT (now SEL) or the matrix with SEL (now EDIT); 7_long
  and 2_parts (no long SEQ); 8_presets and 13_osc2 (drawn names, the whole remake); 16_string and 19_together (PLAY
  per slot); 17_chaos builds its sounds from INIT; 19_together puts slots 1–3 on INIT with OSC1 a fractal, STRING and
  CHAOS (`level_check.py`: STRING's pluck may sit 10 dB under the middle); 21_extras new (`extras_check.py`). Fixed on
  the way: CRUSH was silent at full AMOUNT (2 bits of full scale), FUZZ and FOLD 12–16 dB louder than dry.
  Owner's FM-1: all four slots and the drums 78 % peak, XRUNS 0, SHED 0; LATCH works; PAN still only gets louder.

- [ ] **P7i Appendix I: GLO4 OUT TEST, long HOME latches**: built 2026-12-08, host tests pass, device build ok (every
  check). Waiting for the owner's report: what each OUT TEST route sounds like on the speaker and on headphones. As
  built: see Appendix I. Tests changed with it: 6_ring and 14_slots (35 pages); 22_outtest new (`out_check.py`).
  Owner's FM-1: the cause was the minijack, not the firmware: pushed fully in, everything is mono (the cancelling);
  pulled out a little, it is all properly stereo. OUT TEST was removed in P7j (Appendix J); long HOME stays.

- [ ] **P7j Appendix J: the intro, the oscilloscope, the CHAOS LFO, GLO4 MIDI, kept sketches, long GLO**: built
  2026-12-08, host tests pass, device build ok (every check). Waiting for the owner's report. As built: see Appendix
  J. Tests changed with it: every test that counts pages (34 again: ARP KEYS and OUT TEST gone, MIDI new); 6_ring
  regenerated; 7_long (long GLO sets SCALE and KEY LOCK); 14_slots and 21_extras (LATCH by long HOME); 20_sketch (the
  LFO list has CHAOS); 22_outtest and `out_check.py` removed; 22_midi and 23_intro new. Documentation: the README
  rewritten as the v2 manual, `docs/DEVELOPING.md` (building, the architecture, the rules, notes for people and AI),
  `docs/PARAMS.md` (every registry ID, made by `host/param_table.c`).
  Owner's FM-1 (Appendix K): the zoom smooth but with occasional horizontal lines (tearing; fixed in P7k); the scope
  "readable and steady"; the CHAOS function, the kept sketch, long HOME and long GLO all work; CPU 76 %. GLO4 MIDI
  not tried yet.

- [ ] **P7k Appendix K: the intro flown by hand, OSC FUNCTION/SETTINGS pages, HOME1–3, one scale, two colours a slot,
  the drums' keys and per-drum functions**: built 2026-12-09, host tests pass, device build ok (every check). Waiting
  for the owner's report. As built: see Appendix K. Tests changed with it: every `expect page` (HOME2 and HOME3 are
  pages 1–2); 6_ring regenerated; the oscillator pages' knob turns in 1_osc, 3_pages, 5_foundations, 10_matrix,
  13_osc2, 16_string, 17_chaos, 19_together, 20_sketch and 22_midi; MIX page navigation (EDIT → HOME) in 4_audio,
  8_presets, 10_matrix, 13_osc2, 14_slots, 16_string, 17_chaos and 20_sketch; 3_pages, 7_long and 21_extras (GLO3's
  knobs, the colours); 12_scope (HOME2 and HOME3 trigger); 18_drums rewritten (black and white keys, SEQ SEQUENCE and
  SEQ DRUM, a fractal track); 23_intro (hand mode).

- [ ] **P7l Appendix L: one clock for every sequence and ARP, long PLAY**: built 2026-12-09, host tests pass, device
  build ok (every check). Waiting for the owner's report. As built: see Appendix L. Test new: 24_sync.

- [ ] **P7m Appendix M: MIDI clock (SEND, FOLLOW), CC in and out, sustain, mod wheel, Program Change, tap tempo,
  GLO5 SYNC, the screensaver**: built 2026-12-09, host tests pass, device build ok (every check). Waiting for the
  owner's report. As built: Appendix M.1–M.4 and M.6 (IDs 226–228 reused, `SET_GEN 3`; `APP_TICK_FAST` sends the
  clock by `plat_midi_rt` at each tick's due time; `midi_stamp = true` for the followed tempo; the screensaver reuses
  the intro's escape bytes and band transfer). Tests new: 25_clock, 26_cc, 27_saver; 6_ring and 14_slots count 35
  pages.

- [ ] **P7m2 Appendix M.5 and M.7: a shared reverb (FX6 REVERB), the screensaver's strange sounds, mute and PLAY**:
  built 2026-12-09, host tests pass, device build ok (every check). Waiting for the owner's report. As built: M.5's
  "As built" and M.7. Tests: 28_reverb and reverb_check.py new; 27_saver rewritten; every test's pages from 15 on
  moved by one (36 pages). The owner confirmed the screensaver (its sounds, PLAY, the keys ending it); the reverb has
  no report yet.

- [ ] **P7n Appendix N: the LFOs' RATE 0.001–100 Hz, the drums' step pages on the top black keys**: built
  2026-12-09, host tests pass, device build ok (every check). Waiting for the owner's report. Test: 29_rates new.
- [ ] **P7n2 Appendix N.4 (option A): LFO3 and LFO4, ENV3 and ENV4, 16 matrix rows, FRB4**: built 2026-12-09, host
  tests pass, device build ok (every check). Waiting for the owner's report (and the CPU meter with rows on ENV3 and
  ENV4). Test: 30_mods new; every test's pages from 26 on moved (40 pages); 5_foundations' bank size 3,832.
- [ ] **P7n3 Appendix N.5: the SOURCE order, LFOs and envelopes always on, ENV + GLO randomizes every preset (names
  kept), basic shapes zoomed out to 8 cycles**: built 2026-12-09, host tests pass, device build ok (every check).
  Waiting for the owner's report. Test: 31_order new; 7_long, 10_matrix, 13_osc2, 17_chaos and 30_mods' SOURCE steps.
- [ ] **P7n4 Appendix N.6: the render lighter (one mip level a table while fading, the second level skipped under 1/8,
  silent slots' effects not worked out), LFO4 and ENV4 gone (38 pages)**: built 2026-12-10, host tests pass, device
  build ok (every check). Waiting for the owner's CPU meter. Test: 30_mods, 31_order, 6_ring and every page number
  from 27 on.
- [ ] **P7n5 Appendix N.7: LFO1-3 on only while a row reads them, row 1 VEL -> AMP +50 % in every drawn FRACTAL
  sound, presets stranger with their number, the screensaver's matrix wild with slow LFOs and envelopes**: built
  2026-12-10, host tests pass, device build ok (every check). Waiting for the owner's report. Test: 32_weird new;
  13_osc2's row counts. (The owner: CPU peak 73 % with all slots running.)
- [ ] **P7o Appendix O: SAVE back to HOME, the LFO pages' knobs as the oscillators', LFO3 a window like LFO1 and LFO2
  (LFO3 SETTINGS, 39 pages, `PRE_VERSION 11`), GLO2's meters**: built 2026-12-10, host tests pass, device build ok
  (every check). Waiting for the owner's report. Test: 33_lfo3 new; 30_mods' LFO3; the pages from 32 on; 10_matrix,
  14_slots and 16_string's 128 destinations; 20_sketch and 22_midi's FUNCTION on K1; 12_scope's limit 20.
- [ ] **P7p Appendix P: presets as SysEx (the SAVE page's SX SND, SX SLOT, SX ALL; dumps received; live edits), the
  web editor and librarian (`web/editor/`), the SEQ page's knobs as the LFOs'**: built 2026-12-10, host tests pass,
  device build ok (every check). Waiting for the owner's report. Test: 34_sysex new, `host/sysex_check.js`,
  the web data check; 11_arp_rec's SEQ FUNCTION on K1.
- [ ] **P7q Appendix Q: the bulk at the ring's pace, PROGRAM 128/SLOT both ways, GLO + PLAY, SysEx TRANSPORT, NOTE
  and RANDOMIZE, the editor's keybed, transport and preset list**: built 2026-12-10, host tests pass, device build ok
  (every check). The owner: "That all seems to work now". Test: 35_play_pc new; 34_sysex's bulk.
- [ ] **P7r Appendix R: 96 named factory sounds for slots 1-3 (`app/factory.c`), the drawn STEPS 4/8/16/32, the README's
  web editor section and screenshots**: built 2026-12-10, host tests pass, device build ok (every check). Waiting
  for the owner's ears and CPU meter. Test: 36_named new; 32_weird, 5_foundations, 8_presets (`banks_made 3`).
- [ ] **P7s Appendix S: a long SEQ on DRUMS' SEQ pages draws a new drum sequence, the LFOs' SYNC RATEs 32 BAR to 1/64
  (`PRE_VERSION 12`), GLO6 SCOPE (CHANNELS, LISSAJOUS, TIME, GAIN), the key in the header only with KEY LOCK**:
  built 2026-12-10, host tests pass, device build ok (every check). Waiting for the owner's report. Test:
  37_scope_drums new; 6_ring, 14_slots, 25_clock (40 pages).
- [x] **P7t Appendix T: a song for each slot (SEQ SONG: up to 32 entries of a preset or REST and 1-64 bars), the
  settings read and written through `fz_io` (2.6 KB of RAM back), swing's gate lengths by the clock's step**: built
  2026-12-10, host tests pass. The device build was run by the owner (the session's network blocks the JieLi
  toolchain); the owner: "it works fine" (memory numbers not reported yet). Test: 38_song new; 6_ring, 18_drums and every `expect page` past 8 (41 pages).

- [ ] **P7t2 Appendix T.2: a sequence library (SEQ LIBRARY: P01-P32 the presets' own, S01-S16 16 more a slot, in
  two new store objects), the song's SEQ column (OWN, Pnn, Snn) and SAME entries**: built 2026-12-11, host tests
  pass. The device build is the owner's (the session's network blocks the JieLi toolchain). Waiting for the owner's
  report. Test: 39_seqlib new; 38_song, 6_ring, 18_drums and every `expect page` past 9 (42 pages).
- [x] **P7u Appendix U: the header's battery gauge (APP_BATTERY_RAW)**: built 2026-12-11, host tests pass. The
  device build was the owner's (the supply_t warning gone); moved under the slots' dots at their request; the
  owner: "the battery gauge looks fine". Test: 40_battery new; the README's screenshots taken again.
- [x] **P7t3 Appendix T.3: SEQ COPY TO LIBRARY (K1 SOURCE, K2 DEST, K3 UNTIL, K4 COPY; the page drawn like SEQ
  SETTINGS)**: built 2026-12-11, host tests pass; the owner: "copy page works". Then (T.3, the owner's next words)
  SOURCE opens on the slot's own preset's (OWN), SEQ SONG's header shows TOTAL - n BARS, and the named factory
  presets draw their sequences (`FAC_GEN` 4): the owner, after installing: "Installed and working". Test: 39_seqlib
  rewritten; 38_song.
- [ ] **P7v Appendix V: DRUMS' SEQ DRUM page K1 FUNCTION, K2 ZOOM (out to 8 cycles), K3 X, K4 Y; the track by the
  black keys alone**: built 2026-12-11, host tests pass. Waiting for the owner's report. Test: 41_drumseq new;
  18_drums.
- [ ] **P7w Appendix W: measuring the audio load**: the worst block (GLO3; the render's counts, the main loop's
  stage, hot blocks by stage), SysEx PERF and the editor's Performance tab with a CSV log, fm1-base's debug stats:
  built 2026-12-11; the owner's first log: average 83 %, peaks to 106 %, no note bursts. **W.2**: the render's
  profile by part, the load by stage, gentler shedding, `audio_ahead`: built, waiting for the owner's report.
  Test: 42_perf new.
- [x] **P7x Appendix X: v3, a clean break**: no older presets, settings or backups load; three oscillators; the FX
  CHAIN; HOME4 MACROS; MUTE and SOLO; SEQ ALL SONGS; KEY LOCK's keys; `app.c` split into parts: built 2026-12-11 on
  branch `v3`, host tests pass (45 sections). Waiting for the owner's report. Test: 43_v3 new; the old-store
  sections of 7_long, 8_presets, 20_sketch, 30_mods, 33_lfo3, 29_rates and 37_scope_drums removed; page numbers
  moved in every test. The owner: "everything works as expected and the audio load is reduced".
- [x] **P7y Appendix Y: v3.1, any effect in any place**: FILTER and REVERB in the FX CHAIN (FILTER in place 1 only),
  FX1–FX4 the places' pages (an empty place passed over), a REVERB in each slot, v3.0 presets converted on load:
  built 2026-12-11 on branch `v3`, host tests pass (the audio checks too, which this Mac had been skipping without
  numpy). The owner: "3.1 is all good". Merged into main (pull request 7). Tests: 43_v3 (the chain, the place pages, `up1` the conversion), 28_reverb
  and reverb_check.py rewritten for the slot's own reverb; 9_fx, 21_extras, 7_long, 3_pages, 6_ring fill the places
  they visit; 21_extras now turns DIST and COMP on.


### Build log (fill in per phase)

| Phase | Image B | RAM B of 98,304 | Pool B of 344,064 | CPU % (owner's FM-1) | Notes |
| --- | --- | --- | --- | --- | --- |
| v1 | 128,112 | 43,576 | 164,952 | not measured | installed with M-Flasher, works |
| P0 | 131,392 | 44,284 | 164,952 | 30 (peak) | registry, slots (`NSLOTS 1`), voice pool, CPU meter on GLO. Owner's FM-1: peak 30 %, XRUNS 0, SHED 0. |
| P1 | 137,344 | 44,544 | 164,952 | not measured | 21-page ring, long presses, LEDs, acceleration, header. Owner: all working well. |
| P2 | 151,460 | 52,160 | 164,952 | not measured | presets, banks, first run, SAVE page, RANDOMIZE, backup built in. Owner: all phase 2 tests passed. |
| P3+P4 | 172,180 | 54,708 | 156,736 | 43 (peak) | filter types, int16 delay + SYNC, chorus, ENV2, LFO2, finer windows with fast rebuild paths, the matrix. Owner's FM-1: peak 43 %, XRUNS 0, SHED 0; the full test list not reported yet. |
| P3+P4 fix | 173,524 | 54,756 | 164,936 | not measured | the gliding table fade for a moving window (4 table buffers per slot, the phase tag). |
| P5+P6 | 176,836 | 59,488 | 164,936 | not measured | pressed-notes ARP + TRIGGER, recording (REC page, real time and step), HOME scope (tap 2 KB + its copy 2 KB in RAM). |
| pre-P7 | 184,428 | 62,292 | 201,736 | not measured | OSC2 (+36.8 KB pool: 4 tables + unfolded values), basic shapes, ARP order modes, MIX page, footer tracks, 16-letter names, factory remake. |
| pre-P7 (2) | 185,948 | 62,348 | 201,736 | not measured | Appendix E: REC arm/disarm and clear to rests, SUSTAIN steps (and from held keys), the SEQ FUNCTION RECORD (`P_SSRC`). |
| P7a | 188,944 | 59,452 | 327,928 | not measured | 4 slots (FRACTAL + 3 silent stubs), presets per engine (objects 18–29), pages per engine, a delay per slot (+16,384 B pool), `slot[4]` in the pool (40,176 B). Pool left: 16,136 B; RAM left: 38,852 B (section 10). |
| P7b | 202,276 | 88,292 | 331,096 | not measured | STRING: the lines in RAM (`fz_str` 24,576 B), the EXCITE window in the pool (3 KB), voice state, the strum. Pool left: 12,968 B; RAM left: 10,012 B (section 10). |
| P7c + P7d | 234,984 | 93,996 | 334,680 | not measured | CHAOS (the orbit ring 1 KB and seeds in RAM, `fz_bif` 1,920 B pool) and DRUMS (8 voices, `syn_drum`, the GROOVE tone 1 KB pool, single buffered); NPARAM 146 → 226. Pool left: 9,384 B; RAM left: 4,308 B (section 10). |
| P7e (host) + P8 | 234,728 | 93,996 | 334,680 | not measured | CHAOS level 0.3, the STRING union fix, README/words/screenshots/fm1.toml. Pool left: 9,384 B; RAM left: 4,308 B. |
| P7f (App. F) | 245,712 | 91,008 | 333,528 | not measured | slots 1–3 one engine with string and attractor layers; slots 2–3's tables 512 points; the canvas half the main area (drawn in two halves); int16 string lines (24,576 → 12,288 B RAM) with error feedback; 48 + 8 factory sounds; drum SHAPE/COLOR (48 values); NPARAM 226 → 281; banks of 32 per slot (objects 30–33 new). Pool left: 10,536 B; RAM left: 7,296 B. |
| P7g (App. G) | 236,676 | 82,460 | 326,044 | 88 (8 notes, slot 1), SHED 14 | four identical oscillators (int16 512-point tables, 2 each + a shared third per oscillator), STRING and CHAOS as functions (simplified: one Rössler step a sample; a string line of 256 at ÷1–÷8), ETCHSKETCH, MIX1/MIX2, 30 pages, NPARAM 281 → 308, presets 912 B (FRB3; FRB2 converted). Pool left: 18,020 B; RAM left: 15,844 B. |
| P7h (App. H) | 247,888 | 83,008 | 326,060 | 78 (all four slots and drums), XRUNS 0, SHED 0 | envelopes per chunk, `tab_chunk`, the filter per chunk, CHAOS without divisions, silent slots skipped, 5 render functions in RAM (15,212 B of RAMTEXT; 19,796 of 32,768 in all), DIST and COMP (reused IDs, `PRE_VERSION 6`), SPEAKER, 34 pages, voices 8, every preset drawn (`FAC_GEN 2`). Pool left: 18,004 B; RAM left: 15,296 B. |
| P7i (App. I) | 250,688 | 83,040 | 326,076 | not measured | GLO4 OUT TEST (3 globals, NPARAM 309 → 312, 35 pages), long HOME latches or clears. Pool left: 17,988 B; RAM left: 15,264 B. |
| P7j (App. J) | 253,816 | 86,272 | 326,076 | not measured | OUT TEST and ARP KEYS removed, GLO4 MIDI (IDs 309–311 and 229 reused, `SET_GEN 1`), the intro, the oscilloscope HOME (the LFO history 480 B), the CHAOS LFO (a Lorenz per LFO and slot), kept sketches in the settings (4 × 4 × 20 B), 34 pages. Pool left: 17,988 B; RAM left: 12,032 B. |
| P7k (App. K) | 253,928 | 86,336 | 327,396 | 76 (owner, before P7k) | the intro whole-frame (bytes in the canvas tail, then five bands), hand mode; no platform splash (`APP_SPLASH`); OSC FUNCTION/SETTINGS, HOME1–3 with the scope; one scale for slots 1–3 (IDs 32 and 141 reused, `SET_GEN 2`); 2 of 32 colours a slot (settings +8 B); drum FUNCTION per track (RECORD, EUCLID, 14 fractals; X at IDs 133–140; `PRE_VERSION 7`), `dr_ctx` in the pool. Pool left: 16,668 B; RAM left: 11,968 B. |
| P7l (App. L) | 254,832 | 86,380 | 327,396 | not measured | the shared clock (whole beats + fraction; steps counted in 1/24 beats, 32-bit), the sequences and ARPs stepped from it, `EV_SEQ_ALL` (long PLAY). Pool left: 16,668 B; RAM left: 11,924 B. |
| P7m (App. M) | 264,592 | 87,472 | 327,396 | not measured | GLO5 SYNC (IDs 226–228, `SET_GEN 3`), clock SEND (the tick queue, `app_tick_fast`) and FOLLOW (stamped ticks, Start/Stop/Continue/SPP), CC in (the fixed map, 20–23, 102–117, sustain, WHEEL) and out, Program Change, tap tempo, the screensaver (OCT- + OCT+, 10 minutes). Pool left: 16,668 B; RAM left: 10,832 B. |
| P7m2 (App. M.5, M.7) | 269,764 | 90,520 | 335,048 | not measured | FX6 REVERB (the lines 7,650 B of pool, 16-bit floats; `rev_run` in RAM code: 16,820 B of RAMTEXT for the app, 21,404 of 32,768 in all), IDs 230–232 (`PRE_VERSION 8`, `SET_GEN 4`), 36 pages; the screensaver's sounds kept in `sv_keep` (2,736 B RAM) and drawn strange, muted at the start, PLAY. Pool left: 9,016 B; RAM left: 7,784 B. |
| P7n (App. N) | 271,012 | 90,568 | 335,048 | not measured | The screensaver's fixes (sliced picture, latched keys, the signed idle check, sequences stopped) and Appendix N (LFO RATE 0..200 for 0.001–100 Hz, `PRE_VERSION 9`; the drums' step pages, `fu.dpage`). Pool left: 9,016 B; RAM left: ~7,800 B. |
| P7n2 (App. N.4) | 278,632 | 92,568 | 335,380 | not measured | LFO3/LFO4, ENV3/ENV4, 16 rows, FRB4 (956-byte presets: the slots, `sv_keep` and the bank buffer longer), 40 pages. Pool left: 8,684 B (the build's 8 KB spare kept); RAM left: 5,736 B; RAMTEXT 21,480 of 32,768 B. |
| P7n3 (App. N.5) | 279,496 | 92,568 | 335,380 | not measured | The SOURCE order, always-on LFOs and envelopes, the ENV + GLO question (`randomize_all`), `fr_zoom_min`. RAM, pool and RAMTEXT (21,480 B) unchanged. |
| P7n4 (App. N.6) | 277,420 | 92,184 | 335,380 | not measured | The fade on one mip level of each table, a level under 1/8 skipped, silent slots' effect values skipped; LFO4 and ENV4 gone (`SYN_LX`, `SYN_EX` 1; their IDs OLD), 38 pages. RAMTEXT 21,468 B. |
| P7n5 (App. N.7) | 278,932 | 92,200 | 335,380 | 73 (all slots running) | `lx_on`, `pre_wild_rows`, `pre_randomize`'s weird. RAMTEXT 21,396 B. |
| P7o (App. O) | 281,068 | 94,808 | 335,716 | not measured | LFO3 a window (`V_LFO3`, `SYN_NLFO` 3), LFO tables int16 and single (`fz_lfo` 6 KB), `fz_raw` in RAM shared with `fz_v4`, GLO2's meters (`out_pk`), 39 pages, `PRE_VERSION 11`. Pool left: 8,348 B (the 8 KB spare kept); RAM left: 3,496 B; RAMTEXT 21,464 B. |
| P7p (App. P) | 286,572 | 94,888 | 335,716 | not measured | SysEx both ways (frames in `fz_scr.sx`, 642 B, shared with `fz_raw`/`fz_v4`; `frx_*` statics, since fm1-base's USB code has `sx_*`), the SAVE page's SYSEX places, the SEQ page's knob order. Pool left: 8,348 B; RAM left: 3,416 B; RAMTEXT 21,464 B. |
| P7q (App. Q) | 287,164 | 95,144 | 335,716 | not measured | The bulk one frame a screen frame, PROGRAM 128/SLOT, GLO + PLAY, TRANSPORT/NOTE/RANDOMIZE (`frx_qn`, `frx_qs`: 256 B). Pool left: 8,348 B; RAM left: 3,160 B. |
| P7r (App. R) | 308,508 | 95,144 | 335,716 | not measured | The 96 recipes and their reader in flash (`factory.c`: about 21 KB of image); RAM, pool and RAMTEXT (21,464 B) unchanged. |
| P7s (App. S) | 312,824 | 97,224 | 335,716 | not measured | The scope's tap in stereo (`scope_l`, `scope_r`: +2,048 B; the drawing's copy 8-bit, the same 2,048 B), GLO6 (settings +4 B), the drum draw, `SYN_LDIV`. RAM left: 1,080 B; pool and RAMTEXT (21,464 B) unchanged. |
| P7w (App. W) | 331,808 | 95,564 | 335,716 | not measured | The worst-block readout (`syn_blk`, `worst_t`, `ml_at`), SysEx PERF, `debug_stats = true`. RAM left: 2,740 B; pool and RAMTEXT (21,468 B) unchanged. |
| P7w2 (App. W.2) | 332,660 | 97,940 | 335,716 | not measured | The profile by part (`syn_prof`, `prof_t`), PERF version 2, gentler shedding, `audio_ahead` (2 KB of RAM). **RAM left: 364 B**: the next change must free RAM first (plan: the string lines, 16 KB). Pool and RAMTEXT (21,468 B) unchanged. |
| P7x (App. X, v3) | 330,360 | 92,724 | 308,168 | not measured | Three oscillators (the string lines 16 → 12 KB, OSC4's tables and caches out of the pool), the FX CHAIN, MACROS, MUTE/SOLO, ALL SONGS, KEY LOCK's keys; every old-format conversion gone. **RAM left 5,580 B** (was 364), pool left 35,896 B (was 8,348), RAMTEXT 22,004 B (+536: the chain's `delay_pass` inline in `slot_out`). |
| P7y (App. Y, v3.1) | 332,592 | 93,060 | 315,716 | not measured | FILTER and REVERB in the FX CHAIN, FX1–FX4 the places' pages, a reverb per slot (4 × 1,900 int16 lines: pool +7.6 KB over the shared one), v3.0 presets converted. RAM left 5,244 B, pool left 28,348 B, RAMTEXT 23,336 B (+1,332: `rev_pass` inline in `slot_out`). |

---

## 14. Tests to add (host harness, `host/tests/`)

| Test | Checks |
| --- | --- |
| `6_ring.txt` (done, P1) | SELECT through all 34 pages (Appendix H; 21 in P1) forward and back (a screenshot of each). Button groups cycle. K1–K4 change the footer values. |
| `7_long.txt` (done, P1) | A long press of each button toggles its state (`expect`), the LEDs, and that a short press doesn't toggle |
| `8_presets.txt` (done, P2) | First run with the fixed seed: names 1–32 as listed, 33–64 "INIT" and identical, every random value inside its random range. PRESET loads after 300 ms. Edit → `*`. SAVE page rename → write → `reboot` → name and values persist. v1 "FRC1" migration. |
| `9_fx.txt` (done, P3) | Each filter type's spectrum (audio_check: HP removes the fundamental, NOTCH dips at cutoff), delay SYNC time = division at the tempo, chorus makes L ≠ R |
| `10_matrix.txt` (done, P4) | LFO1 → PITCH shows vibrato (pitch track). ENV2 → CUTOFF changes the spectrum over time. A row modulating another row's depth. OFF rows do nothing. A T-class route rebuilds the table without NaN or clicks (`audio_check`: no step > threshold). |
| `11_arp_rec.txt` (done, P5; changed by Appendix E) | Hold C, E, G: exactly those 3 notes in the MIDI out log (`midiclear`, `midi_distinct`, `midi_on_N`), STEP repeats, CHANGE never repeats a note twice in a row (`midi_repeats`). REC arms with a press (`lit_REC`) and disarms with another; step record takes the sequence (FUNCTION RECORD); NOTE GEN/REST/SUSTAIN, GEN restores a step, real-time record (and the key sounds with KEYS = TRANSPOSE), a key held over steps writes SUSTAIN, the steps survive a quick save and reboot, a long REC makes every step a rest, a note with 3 SUSTAIN steps sounds ~3.5 steps (`seq_held10`), FUNCTION away from RECORD plays all GEN and back to RECORD the recorded steps. |
| `12_scope.txt` (done, P6) | Quiet: free running. A held A3: the trace stands on its period (`scope_trig`) and stays still (`scope_diff`). Three octaves down: too low for 2 periods, free running. |
| `13_osc2.txt` (done, pre-P7) | OSC2's pages and FUNCTION through the basic shapes (NOISE's segments in the render), MIX/RING/PM recordings, LFO1 → MIX on the footer, ARP UP and RANDOM (3 distinct notes, UP never repeats), EDIT from the ARP page, RANDOMIZE keeps ARP MODE and ARP on, 16-letter names, 1–2 rows in factory presets, SAVE held at power-on: cancel, then remake. |
| `14_slots.txt` (done, P7a; P7c) | ALGO through the 4 engines (`engine`, the colours differ: `themes_differ`); each engine's presets and pages (CHAOS: EDIT1–EDIT2; DRUMS: no ARP or ENV, its SEQ); SELECT skips the pages an engine lacks; MIDI channel 1 plays slot 1 whichever slot is edited; a quick save writes the engine's own bank; the slot survives a reboot; a latched chord in slot 1 keeps sounding while slot 3 plays. |
| `16_string.txt` (done, P7b) | The factory set made on first run (objects 18 and 21 written); the EDIT ring EXCITE, EXCITE, STRING, BODY, STRUM; RANDOMIZE keeps it STRING and undoes; six strings at most. `string_check.py`: the pitch within 10 cents from C2 to C7; T60 within 20 % of DECAY at C3 and C6; BOW holds while the key is held (a pluck falls 10 dB or more); POSITION ½ puts the even harmonics 20 dB or more under the odd; the EXCITE FUNCTION moves the harmonics by more than 3 dB. The strum: with STRUM on an ARP holding three notes plays about three times the notes (27 → 79), and the SEQ with CHORD TRIAD three times as many as with NOTE (20 → 62). |
| `17_chaos.txt` (done, P7c) | The factory set made on first run (objects 22 and 25); EDIT1 shows a preview orbit with no voice and the voice's with one; four voices at most; the bifurcation picture finishes (240 columns), one peak at low CHAOS, five or more at full, and starts again on a new SYSTEM. `chaos_check.py`: ROSSLER TONE's pitch within 10 cents at C3, C4, A4 and C6 (LOCK 90 %); PERIOD DOUBLE's sub-octave −19 dB (period 1: below −70 dB); FEIGENBAUM's LFO sweep never silent over 4.8 s (not 60 s: the host test's length); SYNC EVERY 4 repeats after 4 turns (0.997, SYNC OFF 0.78); every system at CHAOS 0 and 1, and at C7 at full CHAOS, sounding and finite. |
| `18_drums.txt` (done, P7d; P7k) | The factory kits made on first run (objects 26 and 29); the black keys as pads (General MIDI notes 36, 38 out), the FRACTAL drum on the eighth; KIT and MIX with TRACK; PLAY plays BASIC BEAT's kick 4 times a bar; the white keys toggle the picked drum's steps with the key LEDs (half lit a hit, lit an accent: VALUE on REC); a black key picks the drum the white keys show; SEQ SEQUENCE STEPS 8; SEQ DRUM: TOM EUCLID 3/8 on steps 1, 4, 7, then WEIERSTRASS: none at DENSITY 0, nearly all at 100; an edited fractal track becomes RECORD; a pad recorded in real time; a long REC clears; the pattern survives a save and a reboot. `drum_check.py`: each drum peaks above −34 dB and falls 40 dB within 1.4 s, the kick's spectrum centred below 400 Hz and the hats' above 3 kHz, no two drums alike (spectra below 0.95), the choked open hat silent from 250 ms. |
| `19_together.txt` (done, P7e) | All four slots at once: FRACTAL chord, STRING and CHAOS notes over MIDI channels 2 and 3, DRUMS on PLAY; every slot sounds, no NaN, `level_check.py` balances the engines and keeps the sum's peak under 0.95. |
| `15_smooth.txt` (P8, not written) | One slow detent of each waveform knob changes the OSC table by less than a threshold (max \|Δ\| per sample, against a full-range turn). The slide and re-finish results equal a full rebuild at the same view within 1e-4. LFO1 → X and LFO1 → Y at 2 Hz for 3 s: no clicks (largest sample-to-sample jump of the output, and a spectral-flux check in `audio_check.py`), and ~60 table swaps a second in the log. A v1 view migrates to the same waveform. |
| `22_midi.txt` (done, P7j) | GLO4 MIDI: the default channels (1, 2, 3, drums 10); a note on channel 2 plays slot 2 while slot 1 is edited; two slots on channel 1 both play (layering); a channel no slot listens to plays the edited slot. Long GLO turns SCALE and KEY LOCK on, and off again. ETCHSKETCH kept: a drawing survives a change to another FUNCTION and back; RESET draws the flat line, RANDOM a new one. The LFO FUNCTION list reaches CHAOS (the Lorenz LFO on, and off on another function). |
| `23_intro.txt` (done, P7j; P7k) | The intro runs on its own and ends on HOME after its time; a press ends it at once without acting (the page stays HOME). Screenshots of the zoom and the title. A knob turned during it hands the zoom over (`introhand`): it is still on 400 frames later, K1 zooms in, K4 blends to the Julia set, and a key ends it on HOME. |
| `24_sync.txt` (done, P7l) | One clock: an ARP started while slot 1's sequence plays waits for the next 1/16 and runs in step with it (its 8 steps twice to the sequence's 16); slot 4 at 1/8 joins at half slot 1's step count; a long PLAY puts both sequences and the ARP on step 1 at once, and 50 frames on they are still in step (7, 3, 7); PLAY stops slot 4 alone, a long HOME stops everything. |
| `25_clock.txt` (P7m) | MIDI clock SEND and FOLLOW, Start, Stop, Continue, Song Position, the ARP with no clock (Appendix M.4). |
| `26_cc.txt` (P7m) | The CC map, CC 20–23, sustain, the WHEEL source, Program Change, CC OUT, tap tempo (Appendix M.4). |
| `27_saver.txt` (P7m, P7m2) | The screensaver: OCT- + OCT+, its strange sounds, muted at the start, PLAY on and off, a key ends it with the slots' sounds back, the 10-minute timer (Appendix M.6, M.7). |
| `28_reverb.txt` (P7m2) | SIZE, TONE, SEND, two slots' sends, a stereo tail (Appendix M.5). |
| `30_mods.txt` (P7n2) | ENV3/ENV4 and LFO3/LFO4 pages and defaults, LFO3 SQUARE restarted by a note (+100, then -100), ENV3 through attack, sustain and release, rows 12 and 13 (the page scrolls), a save and reboot, an FRB3 bank converted (version 8's RATE moved, v1's ID reset, rows 1 and 8 kept; version 9; INIT) (Appendix N.4). |
| `31_order.txt` (P7n3) | The SOURCE knob's order (OFF, VEL, KEY, PRESS, ENV1–3, LFO1–3, WHEEL, RAND, ARP, SEQ1, SEQ2; N.6), ENV and LFO lit dim by a row and with no long press, ENV + GLO: another button and a key say no (the key plays nothing), PLAY randomizes 128 presets with their names kept, the ARP's SQUARE zoomed out to 2^-3, an oscillator's ZOOM kept at 0 (Appendix N.5). |
| `33_lfo3.txt` (P7o) | LFO1's K1 FUNCTION and K2 ZOOM; LFO3's FUNCTION, ZOOM, X, Y, its SETTINGS' PHASE, CHAOS run as an attractor, a row reading it, its values among the 128 destinations (324 not), a long SEL on its window; SAVE back to HOME, LFO3 kept after a reboot; a version-10 bank's LFO3 SQUARE made its window's (RATE, RETRIG and the row kept); GLO2's meters (one slot, then four over MIDI; falling after) (Appendix O). |
| `34_sysex.txt` (P7p) | The SysEx protocol both ways: HELLO/INFO, a bad sum, LOAD, GET of the working copy into a file and back, SET (a value, a global, a bad ID), NAME, ROW, VIEW, FUNC, STEPS, STORE and GET of a stored preset, NAMES, GLOBALS, BULK of every slot (256 DUMPs and an END), the SAVE page's SX SND, SX SLOT and SX ALL with their screens, no computer, a DRUMS round trip; then `host/sysex_check.js` reads its files with the web editor's codec (Appendix P). |
| `35_play_pc.txt` (P7q) | GLO held + PLAY (all four from step 1, again: all stop), PLAY alone, PROGRAM 128 (Program Change in: slot and preset, the edited slot; out from PRESET), SLOT in and out, SysEx TRANSPORT, NOTE (KEY LOCK snapping), RANDOMIZE and its undo (Appendix Q). |
| `37_scope_drums.txt` (P7s) | A version-11 preset's LFO SYNC RATEs moved 3 on (`ldiv_v11`), LFO1's SYNC RATE from 32 BAR to 1/64, GLO6 (page 39) and its four settings kept over a reboot, the scope triggered, screenshots of L+R, L/R, LISSAJOUS and 2 MS; the header's key only with KEY LOCK (`keylock_shown`); a long SEQ on DRUMS' SEQ page (KICK on step 1, SNARE on the backbeat, undone within 3 s, 200 draws all steady with another drum heard: `dseq_bad` 0), nothing on HOME (Appendix S). |
| `36_named.txt` (P7r) | Every recipe reads (`fac_bad` 0), 1,000 random draws with STEPS 4/8/16/32 only (`rnd_steps_bad` 0), GRAND PIANO's and DEEP BASS's names, DEEP BASS two octaves down with a LOW24 filter below INIT's, BELL ARP's ARP on (8 steps) and its envelope, MANDELBROT CHOIR's rows (Appendix R). |
| `32_weird.txt` (P7n5) | LFO1 and LFO3 on only while a row reads them, preset 1's row 1 VEL -> AMP 50 % (Appendix R: GRAND PIANO's 4 rows; SITAR at 32 one), RANDOMIZE on preset 32 8 rows or more, the screensaver 10 rows or more and LFO1's RATE slow (Appendix N.7). |
| `29_rates.txt` (P7n) | The LFOs' RATE at its ends (1000 S, 100 HZ) and INIT's, the old scale moved to the new one, the drums' step pages (F#5, C#5, D#5, OCT), none with 16 steps (Appendix N). |
| `21_extras.txt` (done, P7h) | DIST's three types and MIX 0, COMP on a loud and a soft note, PAN hard left with the jack in, SPEAKER MONO and MONO INV with the jack out (stereo again with it in), GLO2's faders set another slot's LEVEL, LATCH off silences the slot, PLAY per slot and a second slot joining in step, a delay's tail after the voice is free. `extras_check.py`: each DIST type moves the harmonics by 4 dB or more on average within 6 dB of the dry's loudness, MIX 0 dry, COMP narrows the loud−soft gap by 3 dB or more, MONO's L = R and MONO INV's L = −R to the bit, the tail above −40 dB from the note for 2.6 s. |
| `5_foundations.txt` (done, P0) | the registry, slots, the CPU meter, the harness's new commands and checks |
| existing 1–4 | must keep passing, `audio_check` included (pitch < 10 cents, off-harmonic < −30 dB). Rewritten in P1 for the ring (the oscillator is edited on EDIT1/EDIT2). |

---

## Appendix A: v2's changes (2026-12-05)

- The SELECT encoder only moves through the pages, in a ring: HOME, SAVE, ARP, SEQ, REC, FX1–FX3, SEL (the matrix),
  ENV1, ENV2, LFO1's wave and settings, LFO2's wave and settings, EDIT1, EDIT2 and the GLO pages (section 3.1).
- The four knobs set the four values at the bottom of each page (3.2); every page's header shows the preset's name,
  with `*` once edited (3.3).
- 64 presets: 32 named with fractal puns and random values on the first run, then 32 INITs (5.3); the SAVE page names
  a sound and picks its place (5.4); PRESET picks among them, ALGO which of the four running slots is edited (4.4).
- A long press turns a function on or off: the ARP, the FX, the LFOs, GLO's scale (4.1).
- FX1 a filter (CUTOFF, RESONANCE, DRIVE, TYPE), FX2 a delay (TIME, REPEAT, MIX, SYNC), FX3 chorus / flanger (6.1–6.3).
- ENV1 the amp's, ENV2 for the matrix (6.4); LFO1 and LFO2 each a wave page and a settings page with RETRIG and PHASE
  (6.5).
- EDIT1 ZOOM, X, Y, DETAIL; EDIT2 MORPH, MORPH2, EDGE, FUNCTION (6.6); GLO1 SCALE (more scales), ROOT, TEMPO, LATCH;
  GLO2 SWING, VOICES, KEY LOCK, THEME (6.7).
- HOME: the preset's number and name and an oscilloscope (6.8). The ARP plays only the held notes, spread over the
  window's height, each when the window is nearest it (6.9). REC writes new notes over the sequence (6.10).
- SEL, the modulation matrix: rows of source, destination and depth, with every value a destination (section 7).

## Appendix B: finer waveform editing (2026-12-05)

- Waveform editing in finer steps, so a turn moves the window smoothly, and every waveform value, X and Y included, a
  matrix destination (section 6.11).

## Appendix C: RANDOMIZE and a colour per slot (2026-12-05)

- A RANDOMIZE function on an edit page (section 6.12).
- Each of the four slots' text in a colour of its own (section 8.8).

## Appendix D: OSC2, basic shapes, ARP modes, clearer screens (2026-12-07)

- OSC2: a second oscillator like the first, morphed and faded into it, with its own two pages (EDIT3, EDIT4).
- Clearer screens: preset names at most 16 characters, so the fonts can be larger.
- The four values at the bottom show their modulated value, as the SEL page does.
- Basic shapes beside the fractals: SINE, TRIANGLE, SAW, SQUARE, STAIRS and NOISE.
- ARP modes UP, DOWN, UP-DOWN, CONVERGE, DIVERGE and RANDOM beside FRACTAL.
- Fixed: EDIT from an LFO or ARP page showed that window instead of the oscillator's (Q8).
- The generated presets get only a couple of matrix rows; RANDOMIZE changes the sound only, not the sequence or the
  ARP (Q13).

## Appendix E: REC arm and clear, SUSTAIN steps, SEQ RECORD, four engines (2026-12-07)

- REC: a press arms recording (its light on), a second press stops it; a long press clears the sequence to rests
  (section 6.10).
- The SEQ FUNCTION RECORD plays the last recorded or edited sequence; any other FUNCTION makes every step from that
  function. A step is GEN, REST or SUSTAIN (the last note held a step longer).
- Phase 7 re-planned as four different engines, one per slot: this fractal engine, a Karplus–Strong string, a novel
  one (CHAOS: strange attractors) and a synthesized drum machine and sequencer (section 8).

## Appendix F: slots 1–3 one engine, more drum controls (2026-12-08)

### F.1 The engine (slots 1–3)

- `SYN_ENGINE` is `{FRACTAL, FRACTAL, FRACTAL, DRUMS}`. ENG_STRING and ENG_CHAOS stay as numbers (presets store
  P_ENGINE) but no slot runs them. A preset is loaded into a slot only if its engine is the slot's.
- **A voice has three layers**, each with its level (EDIT6 LAYERS: P_LFRAC, P_LSTR, P_LCHA, IDs 226–228): OSC1 + OSC2
  as before; the string (section 8.4), plucked by OSC1's or OSC2's current table (EXCITE on EDIT7, P_SEXC 232; the
  separate EXCITE window of P7b is gone); the attractor (section 8.5). Velocity scales the oscillators and the
  attractor (`vg`) and the string's pluck. The mix is `lf·osc + lc·cha + ls·str`, then ENV1 and the filter.
- **FEED** (P_FEED 229) drives the string with the oscillators and the attractor, scaled like the bow
  (`1.5 · FEED · (1 − G)`), so the string rings as a resonator; it runs while the note is held.
- **TUNE** (EDIT7): STR PITCH and CHA PITCH (P_STRSEMI 230, P_CHASEMI 231, ±24 semitones) and the pluck's NOISE.
- **Cost**: a layer whose level is 0 and that no matrix row moves is not computed (`layer_on`); the oscillators also
  run when only FEED needs them. Polyphony: 6 voices while the string layer is on (the lines), 4 while the attractor
  is (as CHAOS had). The CPU with all three layers in three slots is unmeasured: the first thing to read on the FM-1.
- **Matrix**: LAYERS' four values and CHAOS, SHAPE, VIEW, FOLD are destinations (per voice). The destination list is
  the same for slots 1–3 (113).
- **The string line is int16** (`fz_str`, 6 lines × 1,024 × 2 B = 12,288 B, half of P7b's). A sample is written with
  first-order error feedback (`serr`): plain truncation toward 0 damped high notes, which pass the line more often
  (T60 at C6 1.0 s for a DECAY of 1.86 s); with the feedback C3 and C6 both measure 1.82–1.84 s. Below 4 LSBs (about
  −72 dB) a string is dead and costs nothing.

### F.2 Pages

The EDIT group has twelve pages in slots 1–3: EDIT1–EDIT4 (OSC1, OSC2), MIX, EDIT6 LAYERS (each layer's level, its
waveform drawn beside it), EDIT7 TUNE, EDIT8 STRING, EDIT9 BODY, EDIT10 STRUM, EDIT11 ATTRACTOR, EDIT12 ORBIT. The
ring has 31 pages (PG_LAYER .. PG_ORBIT inserted before GLO1: GLO1 is page 29, GLO2 30). DRUMS shows four EDIT pages
(KIT, MIX, SHAPE, COLOR) and skips the rest.

### F.3 DRUMS' new controls

Six more values per track (P_DSWP0 233 .. P_DVEL0 + 7 = 280), on EDIT3 SHAPE (SWEEP, BEND, SNAP) and EDIT4 COLOR
(NOISE, ATTACK, VELO), each page with a bar per drum. SWEEP ±50 scales the pitch's fall ×¼..×4 (the kick, tom, snare,
perc and FRACTAL tones; the clap's and hats' filter fall); BEND ±50 its time ×¼..×4; SNAP a 2 ms click; NOISE ±50 the
noise ×¼..×4, and above 0 some noise in the tonal drums; ATTACK a fade-in of 0–50 ms; VELO velocity's share of the
level (100: as before). At their defaults every kit sounds as it did. Not matrix destinations (MOD_NONE).

### F.4 Presets and the store

- **32 presets a slot**: 1–16 factory, 17–32 INIT. `PRE_VERSION 4`, `PRE_MAXVALS 296`, a preset 820 B, a bank of 4
  3,288 B (`BANK_MAGIC` "FRB2"). Slot g's bank b: slot 1 objects 2–9, slot 2 10–17, slot 3 18–25, slot 4 26–29 and
  30–33 (`OBJ_XBANK0`, new, at 0x9C000–0xA3FFF, free before). Old banks (FRB1) are not read: the first start of this
  version makes every slot's factory set over them. The backup has the new objects (`APP_BACKUP_VERSION 2`).
- **Factory sounds** (generated table `HYB_FACTORY`, 48 rows): slot 1's lead with the oscillators (MANDEL MADNESS ..
  COASTLINE CRUISE), slot 2's with the string (MANDEL-LIN .. STRANGE GUITAR; the first 8 are P7b's), slot 3's with the
  attractor (ROSSLER TONE .. DOUBLE SCROLL; the first 8 are P7c's, with their LOCK, SYNC and DRIFT). Each has a
  matrix row or none. DRUMS adds 8 kits (TRAP FRACTAL, TECHNO RIEMANN, SNAPPY BREAKS, DUB CHAOS, SOFT BRUSH, HOUSE
  CANTOR, ZAP KIT, GLITCH EUCLID) that use the new controls. The random factory draw of phase 2 is no longer used.
- **The remake** (SAVE held at power-on) makes every slot's 1–16 again; 17–32 are kept.

### F.5 Memory

The layers needed slots 2 and 3 to have oscillator tables, and the int16 lines paid part of it:

- **pool**: slots 2–3 keep their tables at 512 points (`SYN_SMALL`, from mip level 1; NMIP_S 2), and the canvas
  became half the main area (`APP_CANVAS_PX 240 × 82`, `main_halves` draws the main area in two passes; the
  pictures that move (scope, string, orbit) take their state on the first pass only).
- **RAM**: the int16 string lines (−12,288 B).
- Device build: image 245,712 B; RAM 91,008 of 98,304 (7,296 left); pool 333,528 of 344,064 (10,536 left, above the
  8 KB the build wants).

## Appendix G: four oscillators a voice, ETCHSKETCH, a lighter STRING and CHAOS (2026-12-08)

### G.1 The engine (slots 1–3)

- **Four identical oscillators** per voice (`SYN_OSC 4`). Each has a window (OSC1 `V_OSC`, OSC2 `V_OSC2`, OSC3
  `V_OSC3`, OSC4 `V_OSC4`), a LEVEL, a PITCH (±24 semitones) and a DETUNE (±50 cents); OSC2–OSC4 have a MODE.
  Appendix F's layers are gone: the string and the attractor are **functions** an oscillator may have.
- **FUNCTION** (17): the 8 fractals, SINE, TRI, SAW, SQUARE, STAIRS, NOISE, **ETCHSKETCH** (14), **STRING** (15),
  **CHAOS** (16). An LFO's, ARP's or SEQ's window has the first 15 only (`FR_NWIN`): STRING and CHAOS are played by a
  voice, not read as a curve.
- **MODE** (OSC2–OSC4): MIX (heard at its LEVEL), RING, PM or FEED: oscillator n acts on oscillator n − 1 with its
  LEVEL as the depth, and is not heard itself. The render runs OSC4 first, then OSC3 .. OSC1. RING multiplies;
  PM bends a table's phase; FEED bends a table's frequency (linear FM), goes into a string's loop (it rings as a
  resonator, held while the key is) and forces an attractor. On a STRING or CHAOS oscillator PM acts as FEED.
- **Cost**: an oscillator is computed only when it is heard (LEVEL above 0, or a matrix row on its LEVEL) or when it
  modulates one that is (`osc_active`). INIT plays OSC1 alone. Every voice may play any function: 8 voices
  (Appendix F's caps of 6 and 4 are gone).
- **STRING** (simplified): a line of 256 int16 per voice per oscillator (8 × 4 × 512 B = 16,384 B, in RAM), run at
  ÷1, ÷2, ÷4 or ÷8 of the sample rate for low notes (the output interpolated between steps), a 2-tap DAMP low-pass,
  an allpass fraction with the low-pass's phase delay taken off the tuning, error-feedback writes (as F.1), and a
  dead line costs nothing. The pluck is noise low-passed by PLUCK and combed at POSITION. No BOW, BODY, STIFFNESS or
  SPREAD. Window values: MORPH DECAY (0.1–20 s), MORPH2 DAMP, X POSITION (0.02–0.5 of the string, X wraps as a
  triangle), DETAIL PLUCK (dark .. bright), Y DRIVE (×1–5 into EDGE).
- **CHAOS** (simplified): one system, Rössler (a = 0.1 + 0.2 TEXTURE, b = 0.2, c = 2 + 4.5 CHAOS: period 1 at 0,
  doublings, chaos near 1), one semi-implicit Euler step a sample (z's decay implicit, so it never blows up; halved
  while the step is over 0.2: high notes take 2–4). Its step is trimmed from the time between turns (y crossing 0
  upward), so it plays in tune; the slot remembers the last trim, so the next note starts in tune. The output is
  x blended toward z by SHAPE, a DC blocker and a level follower. Window values: MORPH CHAOS, MORPH2 SHAPE, X SEED,
  DETAIL TEXTURE, Y DRIVE; ZOOM does nothing. No SYSTEM, LOCK, SYNC, FOLD or DRIFT, no orbit ring or bifurcation
  picture (the window shows the orbit, worked out by `fr_prep`).
- **ETCHSKETCH**: a wave drawn by hand, 32 points of 16 levels, held in the window's first 16 bytes (X, Y, ZOOM,
  MORPH, MORPH2); DETAIL is the pen's column and the spare byte SMOOTH. EDIT1: K1 PEN X moves the pen across (each
  column it passes takes the pen's level), K2 PEN Y moves it up and down, K3 SMOOTH (STEPS, LINES, CURVES), K4 SHAKE
  (each point a quarter of the way to the middle). It starts as a sine. It is a basic shape (a table like SAW's);
  the matrix never moves it (`want_view` leaves it); a slide is never used (each change a full build).
- **Tables**: 512 points as int16 (`syn_tab_t`, `SYN_TQ` 8,192), 7 mip levels, 2 buffers per oscillator and a third
  per oscillator index that any slot may take while no slot reads it (`fz_mipx`), so a gliding window (LFO → X)
  always has one waiting as a fade ends (`x_no_zipper`: frame-rate part 2.7×).

### G.2 Pages

The EDIT group has ten pages: **MIX1** LEVELS (K1–K4 the four levels; the four windows small, OSC1 and OSC2 above,
OSC3 and OSC4 below, and between them one period of the mix as the voice makes it, the modes included), **MIX2**
TUNING (K1 OSC picks the oscillator, K2 PITCH, K3 DETUNE, K4 MODE; a table of all four), then EDIT1/EDIT2 (OSC1),
EDIT3/EDIT4 (OSC2), EDIT5/EDIT6 (OSC3), EDIT7/EDIT8 (OSC4): the first of each pair K1 ZOOM, K2 X, K3 Y, K4 DETAIL,
the second K1 MORPH, K2 MORPH2, K3 EDGE, K4 FUNCTION. Each knob's name follows the function (DECAY, POSITION, PEN X ..).
EDIT goes to MIX1, then on through the group; a long EDIT on an LFO, ARP or SEQ page still opens EDIT1/EDIT2 for its
window. The strum moved to the ARP group (**ARP STRUM**, page 4: STRUM, STROKE, CHORD, RING). The ring has 30 pages:
HOME 0, SAVE 1, ARP 2–4, SEQ 5–6, REC 7, FX 8–10, MATRIX 11, ENV 12–13, LFO 14–17, MIX1 18, MIX2 19, EDIT1–EDIT8
20–27, GLO 28–29. DRUMS keeps its EDIT1–EDIT4 and skips MIX1, MIX2 and the ARP pages.

### G.3 Values, presets and the store

- **Registry**: OSC2's values are the old MIX page's (P_OMIX its LEVEL, P_OMODE, P_O2SEMI its PITCH, P_O2DET). New:
  OSC3's and OSC4's windows (P_W3_0 281 .. P_W4_0 + 7 = 296), P_OLEV1 297, P_OPIT1 298, P_ODET1 299, P_OLEV3 300 ..
  P_OMODE3 303, P_OLEV4 304 .. P_OMODE4 307; NPARAM 308. Appendix F's layer, string and attractor values stay as
  numbers on page "OLD" (not drawn, not destinations); the strum's four moved to page ARP. Every LEVEL and PITCH is a
  matrix destination (per voice): the list has 118 for slots 1–3.
- **Presets**: `PRE_VERSION 5`, `PRE_MAXVALS 312`, 8 windows, a preset 912 B, a bank of 4 3,656 B (`BANK_MAGIC`
  "FRB3"). An Appendix F bank ("FRB2", 3,288 B) is converted as it loads (`pre_from_v4`, the last preset first so each
  longer new one covers only old ones done): OSC1 and OSC2 take FRACTAL's level times their mix, the string layer
  becomes OSC3 STRING (DECAY, DAMP, POSITION, PLUCK from its values), the attractor OSC4 CHAOS (CHAOS, SHAPE, FOLD as
  DRIVE); rows to the old values are dropped. It is saved in the new layout the next time its bank is written.
- **Factory sounds** (`HYB_FACTORY`, 48): slot 1's lead with the windows (MANDEL MADNESS .. FRACTAL FM, SKETCHY
  BASS an ETCHSKETCH), slot 2's with STRING (MANDEL-LIN .. STRING QUARTET), slot 3's with CHAOS (ROSSLER TONE ..
  FOUR BODIES). They are made at the first start of this version only where a bank is missing; the remake (SAVE held
  at power-on) makes them again.

### G.4 Memory

Device build: image 236,676 B; RAM 82,460 of 98,304 (15,844 left); pool 326,044 of 344,064 (18,020 left). The float
tables of slot 1 (4 × 1,024 × 4 B) and slots 2–3, the string layer's state, the orbit ring, `fz_bif`, the seeds and
the EXCITE path are gone; the four oscillators' int16 tables (3 × 4 × 2 × 2,040 B + 4 × 2,040 B), their unfolded
windows (3 × 4 × 512 × 4 B) and the string lines (16,384 B, RAM) replace them.

## Appendix H: CPU, the speaker, pages, DIST and COMP, presets (2026-12-08)

### H.1 CPU

**SHED** counts the times the render ran late and fm1-base called `app_overload`, which kills the oldest voice
quickly (`synth_shed`) so the next block is on time: a note cut short. **XRUNS** counts audio blocks that were not
ready in time: a click. Both mean the render's peak went past the 5.8 ms block.

What was done (measured on the host with the same presets before and after; the host's timing means nothing for the
device, only the ratios):

- **Envelopes per chunk**: ENV1 steps once per 32-sample chunk (ramped linearly across it), ENV2 once per chunk and
  only when ENV2 is on; the per-sample coefficients went (`env_next`, `fall_coef_n`).
- **The table oscillator** (`tab_chunk`): the common case (no NOISE, no WARP, no PM or FEED into it) in three tight
  loops: one mip level, two levels crossfaded, or fading from the last table; the fade wraps with compares, not
  `f_floor`.
- **The voice's filter** is picked once a chunk (one loop per type, state in locals, `restrict` pointers); a bypassed
  filter skips the SVF.
- **CHAOS**: an explicit Euler step for z when the step is small (no division); the division only for a large step.
  The level follower's division per sample became a gain ramped across the chunk.
- **Silent slots skipped**: a slot with no voice and no drum sounding, whose effects (chorus, delay) have been below
  1e-5 for longer than they could ring, is not run through `slot_out` at all. Idle: about a third of the load before.
- **The drums**: one loop per drum type (the per-sample switch gone), division-free soft clip (`f_soft3`).
- **RAM code** (`PLAT_RAM_CODE`): `tab_chunk`, `str_run`, `cha_run`, `drum_track` and `slot_out` run from RAM (15,212 B
  of the 32 KB RAMTEXT), out of the way of the XIP cache's misses; they are called through `PLAT_FAR`, and every
  helper they use is always inline (`F_AI` in fmath.h; `F_ALL_INLINE` in synth.c only, so the rest of the image does
  not grow). The build checks they call nothing in the flash.
- **Voices fixed at 8** (VOICES is gone): six would save a quarter of the voice work at full polyphony only, and
  nothing when fewer notes sound. If the owner's FM-1 still sheds with 8 notes, SIX is a one-line change
  (`slot_voices`).

Host result: idle 3× lower; slot 1 and slot 2 with 8 notes about 28 % lower; slot 3 (CHAOS) about 8 % lower (its
cost is the integration itself), before the RAM code, which the host cannot measure.

**Further, if needed** (the owner's readings decide): the second core (`plat_cpu2_*`: slots 1–2 on one core, 3–4 on
the other); six voices; CHAOS at half rate for low notes (as STRING's ÷2–÷8); the voice chunk loop (`voice_chunk`)
itself in RAM (it is too big whole: split it).

### H.2 The speaker

The owner's two reports (centred drums quiet, panned loud; PAN on HOME acting as a volume) both fit a speaker that
hears **L − R**: a centred sound has L = R and cancels; panned, one side wins. fm1-base gives no way to know how the
speaker is wired, so **GLO3 SPEAKER** (global, `P_SPEAKER`) lets the owner try: **STEREO** (as before, the default),
**MONO** (L = R = the mix), **MONO INV** (L = the mix, R = −the mix: an L − R speaker hears it all). It applies only
while nothing is in the jack (`plat_headphones`, `headphones = true` in fm1.toml); headphones always get stereo. On a
mono speaker PAN cannot be heard; it works on headphones.

### H.3 Pages

34 pages. **SEL** has the oscillators' pages EDIT1–EDIT8 (DRUMS: its EDIT1–EDIT4); a long SEL on a SEL or EDIT page
RANDOMIZEs (again within 3 s: undo), on an LFO, ARP or SEQ page it opens EDIT1/EDIT2 for that window. **EDIT** has
MIX1, MIX2 and the MATRIX; a long EDIT turns the matrix on and off. **ARP KEYS** (new, the ARP group's fourth page):
LATCH, KEY LOCK, the keyboard with the slot's notes. **FX4 DIST** and **FX5 COMP** (new). **GLO1**: SCALE, ROOT,
TEMPO, SWING; **GLO2 SLOTS** (new): the four slots' LEVELs as faders in their colours; **GLO3**: COLOUR, SPEAKER and
the CPU meter. **SEQ** has no long press: **PLAY** starts and stops the edited slot's sequence (a second slot started
while one plays takes its step and phase, so they run in step); `seq_on` is always 1 in the engine. LATCH turned off
sends every note of the slot off (`EV_ALL_OFF`).

The ring: HOME 0, SAVE 1, ARP 2, ARP SETTINGS 3, ARP STRUM 4, ARP KEYS 5, SEQ 6, SEQ SETTINGS 7, REC 8, FX1–FX5 9–13,
EDIT1–EDIT8 14–21, ENV1–ENV2 22–23, LFO1, LFO1 SET, LFO2, LFO2 SET 24–27, MIX1 28, MIX2 29, MATRIX 30, GLO1–GLO3
31–33.

### H.4 DIST and COMP

Per slot, after DRIVE, before the chorus and delay. **DIST** (FX4): TYPE FUZZ (`f_soft3`, gain 1 + 30 a²), FOLD (the
window's fold, gain 1 + 7 a) or CRUSH (12 − 9 a bits of a quarter scale, each value held 1 + 23 a² samples); the level
after it 0.7/√gain, so more AMOUNT changes the tone more than the loudness (FUZZ at 100 %: +1.7 dB, FOLD +3.6 dB);
TONE a one-pole low-pass at 500·2^(5.3 tone) Hz; MIX with the dry. **COMP** (FX5): a peak follower (ATTACK 0.1–50 ms,
RELEASE 20 ms–1 s), threshold −30 a dB, ratio 1 + 7 a, half the loss at the threshold made up, the gain worked out per
chunk and ramped; MIX parallel. AMOUNT 0 skips either. Cost: a few multiplies a sample each, only when on.

The registry had no free IDs below NPARAM without renumbering, so DIST and COMP **reuse Appendix F's attractor-layer
IDs** (P_CSYS .. P_CDRIFT, unused since Appendix G: `P_XTYPE` .. `P_KMIX` in params.h). A version-5 preset's values
there are reset to the defaults as it loads (`pre_v5`, `PRE_VERSION 6`); `pre_from_v4` does the same.

### H.5 Presets

Every preset of every slot is drawn at random (`slot_factory`, `FAC_GEN 2`): the first start of this version sees
`banks_made` below 2 and remakes all 8 banks of every slot, **saved presets included**, as the owner asked. Each draw
picks how many oscillators sound (one 25 %, two 40 %, three 25 %, four 10 %), DIST one in five, COMP one in three;
slot 2's OSC1 is a STRING 60 % of the time, slot 3's CHAOS 60 %; DRUMS keep the 16 kits' patterns (twice) with drawn
sounds. Names: two words, at most 16 letters. The seed mixes the tick count, so each FM-1 and each remake gets its own
set; SAVE held at power-on remakes everything again. The harness keeps preset 17 INIT and drum preset 1 the first kit
as it is (the tests' known sounds).

### H.6 Memory

Device build: image 247,888 B; RAM 83,008 of 98,304 (15,296 left); pool 326,060 of 344,064 (18,004 left); RAM code
19,796 of 32,768 (the app's 15,212).

---

## Appendix I: the stereo output and GLO4 OUT TEST (2026-12-08)

### I.1 What the sources say about the output

- **fm1-base** (`device/main_fm1.c` `render_block`): `app_render`'s frames go into the ALNK0 DMA half as they are,
  L then R, after the USB mix (`uac_mix.h`), which only adds the computer's audio and MASTER. Nothing in the platform
  sums, swaps or inverts the channels.
- **felucca-bsp** (`bsp/boards/fm1/fm1_audio.h`, `docs/BOARD_IO.md`): "stereo L,R interleaved, signed Q23", ALNK0
  I2S to an external codec; PC0 MCLK, PC1 BCLK, PC2 LRCK, PC6 data. The headphone switch is PB5 (`fm1_jack.h`);
  the speaker mutes itself in hardware when a plug goes in. No codec registers are set: it has no control interface
  the firmware uses.
- **M-VAVE's own source** ([m-vave/fm1_open](https://github.com/m-vave/fm1_open), `app/board/audio.c`): the same
  ALNK0 set-up (CON3 = 3 | 4 << 5, CON0 bits 7 and 8, the TX channel's mode bits 12 and 14 in CON1; it also runs an
  RX channel for its interrupt clock), 24-bit stereo, and `fm1_output_mix` treats the two channels alike. Reviews say
  the stock engine and effects are **mono**, the same signal on both channels of the stereo jack.
- **Felucca** ([hugelton/Felucca](https://github.com/hugelton/Felucca), `firmware/src/audio.c`, `fx.c`): stereo
  pan and a stereo reverb, written to the DMA as L, R; its issues mention the speaker only for a speaker EQ.
- No source describes the speaker's wiring, and none mentions left and right cancelling.

So the digital path is stereo end to end, as FRACTAL writes it (`synth.c` pans are right: a centred drum is g on
both, hard left 2g on the left). If the speaker heard L − R, the stock firmware (L = R) would be silent on it, and it
is not; yet the owner's reports (centred quiet, panned loud) fit L − R. Only a test on the FM-1 can tell. Whatever
it shows, one speaker cannot play stereo: the best it can do is the whole mix, and stereo is for headphones.

### I.2 GLO4 OUT TEST

*Removed in P7j: the owner found the cause (the minijack's ground, Appendix J). Kept here as what was built.*

A fourth GLO page (35 pages; GLO4 is page 34). While it is open and **ROUTE** is not OFF, `app_render` writes a test
signal over the synth's output (`out_test`), past the slots, SPEAKER and everything else: what the codec gets is
exactly the route. **ROUTE** (`P_OTROUTE`): OFF, LEFT, RIGHT, BOTH (L = R), INVERT (R = −L), SWEEP (equal power, left
to right and back in 4 s), L THEN R (a second each). **SOUND** (`P_OTSOUND`): TONE (330 Hz sine), NOISE, BEEPS (the
tone, 75 ms of every 250 ms). **LEVEL** (`P_OTLEVEL`, 0–100 → 0–0.5 of full scale; MASTER applies). The three are
globals (IDs 309–311); ROUTE goes back to OFF as soon as the page is left. The screen: a meter per channel (amber and
"−" when inverted), what the route should sound like, and whether the jack is in (headphones) or not (the speaker).

What the owner's answers will mean:

| Speaker hears | LEFT | RIGHT | BOTH | INVERT | SWEEP |
| --- | --- | --- | --- | --- | --- |
| L + R (a normal mono sum) | heard | heard | loudest | silent | a little louder in the middle |
| L − R | heard | heard | silent | loudest | silent in the middle |
| L only | heard | silent | heard | heard | fades to the right |

And on headphones LEFT must be in the left ear only, RIGHT in the right; if both ears hear both, the jack is wired
mono, or the codec is mixing.

### I.3 Long HOME

With keys held: the edited slot's LATCH on (`P_LATCH`, as ARP KEYS sets it), so the held notes stay after the keys go
up (the synth checks LATCH at the note-off). On a DRUMS slot it says "LATCH: NOT ON DRUMS". With no key held: every
FRACTAL slot's LATCH off, every slot's notes off and its sequence stopped ("LATCH OFF / ALL NOTES OFF").

### I.4 Memory

Device build: image 250,688 B; RAM 83,040 of 98,304 (15,264 left); pool 326,076 of 344,064 (17,988 left).

---
## Appendix J: the intro, the oscilloscope HOME, the CHAOS LFO, GLO4 MIDI (2026-12-08)

The stereo finding: a plug pushed fully home made the jack's contacts sum or cancel the channels (L − R across the
earpieces is what the owner heard: centred sounds quiet, panned ones loud). The firmware's output was right all along
(Appendix I.1). The SPEAKER setting stays; the README's troubleshooting describes the jack.

### J.1 The intro

At power-on (not on the remake started by SAVE held at power-on), before HOME: a Mandelbrot zoom on Seahorse Valley
(−0.743643887, 0.131825904), 10.5 octaves in 3.6 s with an eased zoom, then the title "FRACTAL / SCOPE" in FONT_L with
a shadow and "FOR THE M-VAVE FM-1" over the darkened picture until 5.2 s. Each frame is drawn in three bands of
240 × 80 (the canvas limit), a point every 2 × 2 pixels; iterations rise from 48 to 208 with the zoom; colour is
smooth (`it + 1 − log2(½ log2 |z|²)`) through a 64-step hue circle that turns as it zooms. Any button or key ends it
at once: that press does nothing else (held buttons are marked done so their release does nothing). The fractal jobs
keep running meanwhile (`jobs_run(2)`), so the first preset's tables are ready. The host's `intro` command runs it.

### J.2 The oscilloscope HOME

The scope fills x 6..234 from y 48: a bezel, a dark green screen, an 8 × 4 graticule with a ticked centre cross, the
previous trace as a ghost, a soft halo under a bright phosphor-green trace. Readouts in the corners: CH1 L+R, the
time base (the held note's name and "2 CYCLES" when triggered on the note, else "1 MS/DIV": 352.8 samples across),
TRIG RISE or AUTO, and the peak in dB.

### J.3 The CHAOS LFO

The LFO FUNCTION list (`FR_NWIN` windows) gets one more choice at its end, CHAOS (`FR_CHAOS`): a Lorenz attractor
per LFO and slot (σ 10, β 8/3, ρ = 25 + 0.03 × MORPH), integrated by Euler in at most 16 steps a chunk, its speed
from RATE. The output mixes x (MORPH2 0) and z (MORPH2 full), scaled into ±1 and driven by DRIVE; SEED moves the
start. It restarts where the LFO's phase would (a note's retrigger, SYNC), and from the start point again on a NaN
or a blow-up. The LFO page draws its recent history (`lfo_hist`, a frame a point) with "LORENZ: NEVER REPEATS". The
oscillators keep their own CHAOS (the Rössler of Appendix G).

### J.4 GLO4 MIDI

GLO4 is now **MIDI**: SLOT 1, SLOT 2, SLOT 3 and DRUMS, each OFF or channel 1–16 (defaults 1, 2, 3, 10). The
registry is full (NPARAM 312 = `PRE_MAXVALS`), so the four reuse IDs: 309–311 (OUT TEST's, never in a preset) and 229
(the retired FEED). A generation byte in the settings (`SET_GEN 1`) resets them to the defaults when older settings
load. A note, bend, pressure or all-notes-off goes to every slot on its channel (two slots on one channel play
together: layering); a channel no slot has goes to the edited slot, as before. The page shows each slot's channel in
its colour and a light that flashes as its messages arrive. MIDI out sends each slot on its own channel.

### J.5 ETCHSKETCH kept, RANDOM and RESET

Each window (OSC1–4, LFO1–2 per slot) keeps its last drawing (`sk_keep`: 16 points, the pen and SMOOTH) when its
FUNCTION leaves ETCHSKETCH and gets it back on return; the drawings live in the settings object (`SET_SK`), so they
survive a power-off. On the second sketch page MORPH is **RANDOM** (each turn draws 3–8 levels joined by cosine
curves) and MORPH2 **RESET** (the flat line); both show "TURN".

### J.6 Long GLO, ARP KEYS removed

A long GLO turns SCALE and KEY LOCK on for the edited slot, or off if both are on ("SCALE + KEY LOCK"); on DRUMS it
says "NOT ON DRUMS". ARP KEYS (LATCH, KEY LOCK) is gone: LATCH is the long HOME, SCALE and KEY LOCK the long GLO (the
three are no longer on any page; the long press says which way it went). The ring has 34 pages: HOME 0, SAVE 1, ARP 2–4, SEQ 5–6,
REC 7, FX1–FX5 8–12, EDIT1–EDIT8 13–20, ENV1–2 21–22, LFO 23–26, MIX1–2 27–28, MATRIX 29, GLO1–GLO4 30–33.

### J.7 Memory

Device build: image 253,816 B; RAM 86,272 of 98,304 (12,032 left); pool 326,076 of 344,064 (17,988 left).

## Appendix K: a smoother intro, pages, one scale and two colours, DRUMS (2026-12-09)

Already there before this request: the long GLO acted on the edited slot only (so a separate key lock per slot needed
nothing new); GLO1's SWING was already global (the drum SEQ page shows the same value); white keys as steps half
existed (REC armed with the transport stopped).

### K.1 The intro

The lines were tearing: each band was sent while the next was computed, and the LCD has no TE line, so the panel
showed parts of two frames. Now `intro_work` computes the whole frame first, a byte per 2 × 2 point (0 inside, else 1
+ the colour index) in the canvas's tail (`IB_OFF`, 7,200 B of the 19,680-pixel canvas), and `intro_show` expands it
into five bands of 48 rows sent back to back (each `cv_begin` waits for the last transfer). The platform's paper
splash is replaced (`APP_SPLASH`, `app_splash`): the first frame of the zoom is shown at once, so the screen goes
black → fractal with no "FRACTAL" card.

A knob turned during the intro hands it over (hand mode, `intro_hand`): no timeout; K1 zooms (±⅛ octave a detent, up
to 16 octaves; a fast turn ×3), K2 and K3 pan by 1/48 of the view, K4 blends toward the Julia set of the centre (c =
(1 − j)·p + j·centre, z0 = j·p; 0–100 %). A frame is computed only after a change; a caption ("ZOOM 5.6 JULIA 60 %
ANY BUTTON: PLAY") shows for 2.5 s after a turn. Any button or key ends it and does nothing else.

### K.2 Pages

SEL's pages are OSC1 FUNCTION (FUNCTION, ZOOM, X, Y), OSC1 SETTINGS (MORPH, MORPH2, EDGE, DETAIL), … OSC4 SETTINGS;
the header names the oscillator, the page and its function in grey. MIX1 and MIX2 moved to HOME as HOME2 LEVELS (the
footer names OSC1–OSC4) and HOME3 TUNING; all three HOME pages draw the oscilloscope, and RANDOMIZE (long SEL) works
on them. EDIT has the MATRIX alone. The ring: HOME1–3 0–2, SAVE 3, ARP 4–6, SEQ 7–8, REC 9, FX 10–14, OSC 15–22, ENV
23–24, LFO 25–28, MATRIX 29, GLO 30–33 (34 pages).

### K.3 One scale, two colours

GLO1's SCALE and ROOT are global values (`P_GSCALE` reuses ID 32, the retired VOICES; `P_GROOT` ID 141, the retired
SPREAD); `pv()` gives them to slots 1–3 in place of each slot's own, so the ARP, SEQ, matrix and key lock all follow
them. DRUMS keeps its own (unused) and its header shows no scale. Older settings (`SET_GEN` < 2) take slot 1's scale
and root. Long GLO is unchanged: SCALE + KEY LOCK for the edited slot.

GLO3 is SLOT, COLOUR1, COLOUR2, SPEAKER, with the CPU meter above, the four slots' swatches and a strip of the 32
colours (`COL32`: the 10 old theme colours first, then 22 more). Each slot keeps two (`slot_col`, in the settings at
`SET_COL`): COLOUR1 is the main colour (titles, values, the header), COLOUR2 the second (traces and the window). Older
settings start each slot with its old theme's pair.

### K.4 DRUMS

Keys: the black keys F#3, G#3, A#3, C#4, D#4, F#4, G#4, A#4 play and pick drums 1–8; with REC armed and the
transport running they record on the step playing. The 16 white keys are the picked drum's steps 1–16 (OCT+ for
17–32), a press on or off; the REC page's VALUE makes the cursor's step an accent. The LEDs: the white keys show the
steps (lit an accent or the playhead, half lit a hit), the black keys light while sounding and the picked one half.

SEQ SEQUENCE: STEPS, RATE, DENSITY (the preset's `P_SDENS`, for every fractal track), SWING (GLO1's). SEQ DRUM: DRUM,
FUNCTION, then K3/K4 by the function (`page_ctl`): a fractal's ZOOM (`P_DDENS0`+k) and X (`P_DX0`+k, IDs 133–140, the
retired string DECAY); EUCLID's HITS (the same ID, shown as "hits/steps") and ROTATE; RECORD's ROTATE. FUNCTION is
RECORD, EUCLID or any of the 14 fractals and shapes (WEIER … NOISE; `DF_FRAC0` + the function). A fractal track
evaluates its own window at the steps (`drum_frac`, `dr_ctx` in the pool) and hits where it rises above 1 − 2 ×
DENSITY/100, an accent well above. The grid marks each track R, E or F and draws fractal tracks' curves. The old
GROOVE window is gone: `PRE_VERSION 7` converts drum presets (`pre_drums_k`): GROOVE tracks become the seq window's
function at its zoom, X spread by track, the sequence DENSITY their average; EUCLID keeps its hits.

### K.5 Memory

Device build: image 253,928 B; RAM 86,336 of 98,304 (11,968 left); pool 327,396 of 344,064 (16,668 left); RAM code
19,796 of 32,768.

## Appendix L: one clock for every slot, long PLAY (2026-12-09)

Before this, a slot whose sequence started while another played copied that slot's step number and time to its next
step: in step only if both had the same RATE, and the ARPs ran on their own (each from its first key).

### L.1 One clock

The render keeps one clock (`clk_whole` beats and `clk_frac`, advanced each 32-sample chunk at the tempo while any
sequence or ARP runs). `grid_n(div)` counts the steps of a RATE the clock has passed, in 1/24 beats (every RATE,
triplets and 1/32 included, is a whole number of them: `DIV_24`), with the swing on the pairs as `step_len` has it,
and how far into the step it is (`seq_pos` for recording). Each slot's sequence and ARP steps when that count
changes (`clk_step`), so they cannot drift apart, a tempo change included; a RATE change counts on from where the
clock is, without an extra step.

Starting (`clk_join`): with nothing running, the clock starts at beat 0 and the first step plays at once, as before.
Otherwise the sequence or ARP waits for the clock's next step of its own RATE and comes in at the step it would have
reached had it started with the clock (`n % STEPS`), so different RATEs and STEPS line up as if started together.
An ARP's first note while something plays can wait up to one of its steps.

### L.2 Long PLAY

PLAY still acts at the press (start or stop the edited slot). Held 0.5 s, it sends `EV_SEQ_ALL` with the slots
whose sequences played when it went down, and the edited slot: those start again from step 1 at the same sample,
every running ARP from its step 1, clocked LFOs at their PHASE, and the clock from beat 0. The message: FROM STEP 1,
N SLOTS. A long HOME with no keys held still stops everything.

## Appendix M: MIDI clock, MIDI CC, tap tempo, a screensaver, then a reverb (2026-12-09)

FRACTAL compared with the other FM-1 firmwares on altstrument.org (devices/m-vave-fm-1), and the most useful and
easiest new features written up here.

What the comparison found (the detail pages of Felucca, FM1 Open, Skiff, LOOM-8, Melodee, SLOOP, X0X, Tessera,
Hortator and FMini-1, and the cards of a few more): FRACTAL's sound has no equal among them, and its matrix, MIDI
channel per slot and CPU meter are as good as theirs. It is behind on **timing and MIDI**: MIDI clock (X0X, Skiff,
FMini-1, Tessera, Melodee, Hortator, LOOM-8, OberVave), CCs and Program Change (X0X, Skiff, Melodee, Tessera, SLOOP,
FMini-1) and tap tempo (X0X, FM1 Open). It also has **no reverb**, which X0X, Skiff, LOOM-8, Hortator, OberVave
and Frodhes all have. M.1–M.4 add the MIDI and tempo features as **P7m**: no new pool, next to no CPU, built on
Appendix L's shared clock and the registry. M.5 is the reverb, **P7m2**, a phase of its own built after the owner
has tried P7m, because it needs a memory budget. Ranked lower and not planned: chord keys, drum step chance and
ratchets, a mono/legato mode, a battery mark in the header. Out of reach for now: song chaining, USB audio per slot,
the second core, Bluetooth MIDI (its heap is more than the RAM left), parameter locks, samples.

### M.1 MIDI clock (GLO5 SYNC: CLOCK)

A new page **GLO5 SYNC** after GLO4 MIDI (page 34; the ring is 35 pages): **CLOCK**, **CC**, **PROGRAM**, and
**TEMPO** again (`P_TEMPO`, as GLO1 shows it; SWING is shown twice the same way). CLOCK is one of:

- **INTERNAL** (the default): as now. Nothing is sent and incoming clock is ignored.
- **SEND**: FRACTAL is the master. It sends 24 ticks a beat (0xF8) all the time at TEMPO, **Start** (0xFA) when the
  transport starts from nothing running (the first sequence or ARP, or a long PLAY), and **Stop** (0xFC) when the
  last one stops (PLAY, a long HOME). Where each tick lands is decided in the render, the place the steps are
  decided: Appendix L counts steps in 1/24 beats (`DIV_24`), exactly MIDI's ticks. For each tick a chunk crosses,
  the render puts a due time in a small ring (`plat_ticks24()` at the chunk's start + its offset in the chunk + one
  block of output latency, so a tick goes out when its step is heard). `app_tick_fast` (`APP_TICK_FAST`, 10 kHz)
  sends it with `plat_midi_rt` when it is due, so the jitter is about 0.1 ms. While stopped, the render keeps a tick
  phase of its own at TEMPO. After Start, the ticks restart from the clock's beat 0, so the first tick after Start
  is the first step (as MIDI wants). Out over USB (the jack has no out).
- **FOLLOW**: another device is the master, over USB or the TRS jack. `midi_in` (in the render) stops skipping
  0xF0–0xFF and takes 0xF8, 0xFA, 0xFB, 0xFC and 0xF2. Ticks are stamped where they land (`midi_stamp = true` in
  `fm1.toml`, `plat_midi_in_t24`):
  - **Tempo**: the average of the last 24 tick intervals (one beat), ignoring a gap of more than 0.5 s. It replaces
    TEMPO for everything timed by the tempo (the sequences, the ARPs, synced LFOs). The main loop also needs it for
    FX2's SYNC time (`sync_time` reads `glob[P_TEMPO]`), so the render publishes it beside `syn_st`. TEMPO itself is
    not overwritten: back on INTERNAL, the old tempo returns. The header's tempo reads `EXT 124`, or `EXT ---` with
    no clock coming in.
  - **Position**: each tick moves a target 1/24 beat on. The render's clock (`clk_whole`, `clk_frac`) moves at the
    measured tempo, but never more than one tick past the last tick received, and jumps forward to the target if it
    has fallen more than a tick behind. So steps cannot run ahead of the master or drift from it. They are heard one
    block (5.8 ms) after the master's tick: predicting a block ahead is left for later, if the owner hears it.
  - **Start** (0xFA): the clock goes to beat 0. Every slot whose sequence is **on** starts from step 1 together (as
    a long PLAY does). In FOLLOW, PLAY turns a slot's sequence on or off, but an "on" sequence only steps while
    clock comes in. Started with no clock, it waits, and the page says WAITING FOR CLOCK.
  - **Continue** (0xFB): as Start, but from the clock's place (Song Position).
  - **Song Position** (0xF2, in 16ths): the clock goes to SPP/4 beats. A sequence then joins at `n % STEPS` (L.1's
    rule), as if it had played from the start.
  - **Stop** (0xFC): the sequences stop and their notes end. They stay on, so the next Start starts them again.
    LATCH and held notes are left alone.
  - **ARPs** step on the followed clock while it runs. With none coming in (nothing for 0.5 s), they run at the last
    tempo measured (TEMPO if none), so an ARP still plays with the master stopped.
  - A **long PLAY** says CLOCK FOLLOWED and does nothing (a restart here would leave the master's bar). Tap tempo
    says the same.

### M.2 MIDI CC, sustain, mod wheel, Program Change (GLO5: CC, PROGRAM)

**CC** is OFF, **IN** (the default) or **IN + OUT**. **PROGRAM** is OFF or **ON** (the default). A message
on a slot's GLO4 channel acts on that slot. One on a channel no slot has acts on the edited slot, as notes do.

- **CC 64, sustain**, in the render (`EV_SUS`). While it is down, a note-off leaves its voice sounding and marks it.
  Lifting the pedal releases every marked voice. The ARP keeps released notes in its held list while the pedal is
  down, and drops them when it lifts.
- **CC 1, mod wheel**, in the render (`EV_WHEEL`): a new matrix source **WHEEL** at the end of the source list
  (`NMS` 12 → 13; a stored row's source is a number, so old rows are unchanged). It is per slot, 0..1. It is not in
  RANDOMIZE's draw (a drawn row on WHEEL would do nothing until a wheel moves).
- **The fixed map**: a CC sets the value as if its knob were turned to the matching place in its range. It applies
  in the main loop, through the same path as a knob turn: the matrix on top, the preset marked edited (`*`), a
  window rebuilt. CCs go from the render to the main loop through a 32-entry SPSC ring of (slot, CC, value). The
  main loop keeps only the last value of each CC per frame.

  | CC | Slots 1–3 | DRUMS |
  | --- | --- | --- |
  | 5 | GLIDE | none |
  | 7 | LEVEL | LEVEL |
  | 10 | PAN | PAN |
  | 71 | RESO | RESO |
  | 72 | ENV1 RELEASE | none |
  | 73 | ENV1 ATTACK | none |
  | 74 | CUTOFF | CUTOFF |
  | 75 | ENV1 DECAY | none |
  | 76 | LFO1 RATE | none |
  | 77 | LFO2 RATE | none |
  | 91 | REVERB SEND (after M.5) | REVERB SEND |
  | 92 | DELAY MIX | DELAY MIX |
  | 93 | CHORUS MIX | CHORUS MIX |
  | 94 | DIST AMOUNT | DIST AMOUNT |
  | 20–23 | K1–K4 of the page shown | K1–K4 of the page shown |
  | 102–105 | OSC1 ZOOM, X, Y, MORPH | none |
  | 106–109, 110–113, 114–117 | OSC2, OSC3, OSC4 the same | none |

  CC 20–23 act only when the message is for the edited slot (a controller's four knobs on the page in front of
  you). X's 0–127 spans one period of a 1-D window (the 32-bit fixed point: `x = v << 25`), or the 2-D fractals'
  pan range. The values jump to the CC's place (no soft takeover). 120 and 123 stay All Notes Off.
- **CC OUT** (CC on IN + OUT): turning a knob whose value is in the fixed map sends its CC on the slot's channel
  over USB, at most once per value per frame. So a DAW records the turns and plays them back. CC 20–23 are not
  sent: they depend on the page. A value set by an incoming CC is not sent back. Loading a preset sends its Program
  Change.
- **PROGRAM**: a Program Change n on a slot's channel loads preset (n mod 32) + 1 of that slot at once (no UNSAVED
  warning: the controller asked). It says PROGRAM 5 and the name, as a PRESET turn does. Bank Select is ignored.

### M.3 Tap tempo

On **GLO1** and **GLO5** (the pages that show TEMPO), **SEQ taps the tempo** instead of opening SEQ. Elsewhere, SEQ
is unchanged. The first tap says TAP. Each further tap sets TEMPO from the average of the last four intervals (up to
four), rounded to 1 BPM and kept within 30–300. A gap of more than 2 s starts again. The header shows the value
large, as a turn does. Running sequences take the new tempo at once without a jump (L.1). The settings are written
`SET_WAIT_MS` later, as for a turn. With CLOCK on FOLLOW it says CLOCK FOLLOWED.

Considered and not taken: X0X's hold HOME and tap SEQ. A long HOME fires at 0.5 s while held and stops everything,
so a slow first tap would stop the music. Hold GLO and tap SEQ is unsafe for the same reason: a slow first tap would
toggle SCALE + KEY LOCK. SEQ has had no long press since Appendix H, but a long press to start tapping is clumsier
than a page that taps.

### M.4 Values, settings and memory (P7m)

The registry is full (`NPARAM` = `PRE_MAXVALS` = 312), so the three GLO5 values reuse Appendix F's layer IDs. They
are page OLD in PARAMS.md. `pre_from_v4` reads them straight from an old preset's bytes, never from the registry,
and the harness's v4 store writer (`v4store`) writes bytes, so neither changes:

| ID | Was | Now | Range | Default | Kept in |
| --- | --- | --- | --- | --- | --- |
| 226 | FRACTAL layer (`P_LFRAC`) | `P_MCLK` CLOCK | INTERNAL, SEND, FOLLOW | INTERNAL | global |
| 227 | STRING layer (`P_LSTR`) | `P_MCC` CC | OFF, IN, IN + OUT | IN | global |
| 228 | CHAOS layer (`P_LCHA`) | `P_MPC` PROGRAM | OFF, ON | ON | global |

`SET_GEN 3` resets the three to their defaults when older settings load. A preset's old values in 226–228 are not
read (globals), so `PRE_VERSION` stays 7. `app.h` gets `APP_TICK_FAST`, and `fm1.toml` gets `midi_stamp = true`. New
render state, about 0.3 KB of RAM:

- the tick ring, 16 × 4 B
- the tick intervals, 24 × 4 B
- the CC ring, 32 × 4 B
- each slot's sustain and wheel

No pool. CPU: a few comparisons a chunk.

Host tests, with new harness commands `midi cc N V [CH]`, `midi pc N [CH]`, `midi clock N [BPM]` (N ticks at that
tempo, stamped), `midi start|stop|cont` and `midi spp N`, and `midi_rt_*` counts of what was sent:

- **25_clock**:
  - SEND: about 24 ticks a beat at 120 BPM, Start with PLAY, Stop with the last PLAY.
  - FOLLOW: with no clock, PLAY waits. 96 ticks at 90 BPM after Start play a 1/16 sequence's 16 steps, and the
    header reads EXT 90. Stop and Start again restart it from step 1. SPP 8 joins it at step 9. The ARP still plays
    with no clock.
- **26_cc**:
  - CC 74 moves CUTOFF on the channel's slot, CC 7 a drum level, CC 20 K1 of the page shown.
  - CC 64 holds a released note until it lifts.
  - A WHEEL matrix row moves a value with CC 1.
  - Program Change 4 loads preset 5.
  - CC OUT sends CC 74 for a CUTOFF turn and nothing for CC 20–23.
  - Tap tempo: four SEQ presses 0.5 s apart on GLO1 set 120. On HOME, SEQ still opens SEQ.

Every test that counts pages (35 now). New screen words in `words.tsv`.

### M.6 The screensaver (P7m)

- **Entering it**:
  - **OCT- and OCT+ together**: the second one pressed while the first is held. The octave step the first press
    made is undone, so the octave is as it was.
  - **10 minutes of no activity**. Activity is a key, a button, a knob or a MIDI message. The timer runs only while
    FRACTAL is quiet: no sequence or ARP running, no note sounding, no LATCH. So a sequence left looping, or a DAW
    playing FRACTAL over MIDI, never starts it.
- **The tune**: a generator in the main loop, on the shared clock's tempo (TEMPO, or the followed tempo), at 1/8
  steps. It plays the slots' **current presets** (their sounds as they are, nothing changed or marked edited). For
  each step and each of slots 1–3, a note sounds with a low chance: about one step in 12 in all, so it is extremely
  sparse. Its pitch comes from that slot's **SEQ window** (the sequencer's fractal), read at a slowly moving place
  and turned into a degree of the shared SCALE and ROOT over two octaves, so it stays in key and sounds like that
  preset's sequence thinned out. The notes are long: a gate of two to four steps. The DRUMS slot plays now and then
  (a soft hit about one bar in two, from its own pattern's first track that has steps), quietly. Only one note per
  slot sounds at a time. The slots' own sequences and ARPs are not started.
- **The screen**: the intro's fractal (the same whole-frame drawing, `intro_work` and `intro_show`), a Julia set
  whose point drifts slowly round the Mandelbrot set's edge. It **reacts to the sound**: the oscilloscope tap's level
  pushes the Julia point and the zoom, each note turns the colours a step (by the note's pitch), and the picture
  breathes with the level. Small grey text at the bottom says SCREENSAVER · ANY KEY.
- **Leaving it**: any key, button or knob. That press does nothing else (as with the intro). The screensaver's
  notes stop (their own note-offs), and the screen returns to the page it was on. MIDI notes coming in still play
  while it runs, but do not end it.
- **Memory**: a few words of state, no pool (the frame's bytes are the canvas's tail, as the intro's are).
- **Test 27_saver**:
  - OCT- held and OCT+ pressed starts it, and the octave is unchanged.
  - It plays a few notes in 30 s, fewer than 2 a second, all in the scale.
  - A key ends it on the page it was on, with no note left sounding.
  - Ten minutes of nothing (simulated) starts it. With a sequence playing, it does not start.

(M.5's test becomes 28_reverb.)

### M.5 Reverb (P7m2, after P7m is confirmed)

**FX6 REVERB** after FX5 COMP (page 15; every page after it moves on one; 36 pages with GLO5). One reverb is
shared by every slot:

- each slot has a **SEND** (a preset value, 0–100, its LEVEL and PAN applied first)
- **SIZE** (decay, 0.3–6 s) and **TONE** (the damping) are global
- the reverb's return goes into the master before SPEAKER

K4 is empty. The slots' chains are unchanged.

- **Network**: Freeverb-style, mono in and stereo out. Four combs with low-pass damping in their feedback, then two
  allpasses on each side with different lengths for width. It runs at 22.05 kHz like the delay, from the mixed
  sends, and reuses the delay's way back to 44.1 kHz. The comb lengths are Freeverb's four longest halved (about
  809, 779, 746 and 711 samples), and the allpasses' 278, 220, 170 and 112. That is about 3,830 int16 samples:
  **7.7 KB of pool**. SIZE sets the combs' feedback (0.70–0.97), TONE the damping (0.05–0.6). Four combs can ring
  metallic. If they do, a slow modulation of one comb's length by ±2 samples is the first fix.
- **Memory**: pool left after P7l is 16,668 B. With the build's 8 KB spare kept, about 8.5 KB can be used, so it
  fits. If not, the fallback is halving slot 1's delay line to slots 2–4's 371 ms (`SYN_DLY_N` 16384 → 8192 frees
  16 KB). That shortens TIME above 371 ms on slot 1 and needs the owner's say.
- **CPU**: about 6 comb and allpass steps a sample at half rate, in `PLAT_RAM_CODE`. Estimated at 1–3 %, to be
  measured on the owner's FM-1 (now 76 % with all four slots).
- **IDs**: the last three OLD IDs, 230 (STR PITCH) → `P_RVSEND` (preset; `PRE_VERSION 8` resets an older preset's
  stale −24..24 to 0), 231 (CHA PITCH) → `P_RVSIZE` and 232 (EXCITE) → `P_RVTONE` (globals; `SET_GEN 4`). After this
  no OLD ID is left. The next value needs a V1 ID (6, 12, 13, 16) after checking the FRC1 load path, or a new preset
  layout. SEND is a matrix destination (`MOD_S`, the ID is below 256) and CC 91. RANDOMIZE gives a send now and then
  (0–40, one draw in three). A long FX does not toggle it (FX1–FX3 only, as now).
- **Test 28_reverb**: a short note's tail lasts longer as SIZE rises (T60 within 30 % of SIZE at three settings).
  TONE darkens the tail (the spectral centroid falls). SEND 0 adds nothing. Two slots' sends both reach it. Mono
  input gives a stereo tail (L and R correlation below 0.9). The page count is 36.
- **As built (2026-12-09)**: as above, with these differences, found by measuring 28_reverb:
  - The lines hold **16-bit floats**, not int16: a sign, a 5-bit exponent for 2^-30 .. 2^1 and 10 bits of fraction
    (`rv_q`, `rv_f`: integer bit work, no soft-float). With int16 rounded, a tail never died: it hummed at a few lsb,
    about −78 dB, for ever (a limit cycle in the combs' loops). Truncated toward zero instead, it died, but far too
    fast once below a few hundred lsb (T60 half of SIZE). The float's error is relative to the value, so a tail falls
    at its rate all the way down. Same memory, 7,650 B.
  - SIZE sets each comb's feedback from the T60 asked (`g = 2^(-3 log2(10) len / (fs T60))`), not a fixed span. TONE
    100 is a damping of 0.05, TONE 0 of 0.6. The sends' gain in is 0.06, the return's 2.0.
  - The reverb is skipped once nothing goes in and its output has stayed below −94 dB for a second.
  - RANDOMIZE's send (one sound in three, 5–40) is worked out from the generator's state without drawing from it, so
    every draw after it, and the harness's presets, are as they were.
  - Measured: T60 0.95, 1.88 and 3.73 s at SIZE 1, 2 and 4; TONE 0's tail centroid 610 Hz, TONE 100's 1,035 Hz; L/R
    correlation −0.44.

### M.7 The screensaver, second version (P7m2)

- **Stranger sounds**: when the screensaver starts, every slot's working sound is kept (slots 1–3 in `sv_keep`, 2,736
  B of RAM; the DRUMS' in `pre_undo`, so RANDOMIZE's undo is lost), with its edited mark. Each slot then gets a sound
  drawn for the screensaver (`saver_weird`): RANDOMIZE's draw, then pushed further:
  - slots 1–3: a slow swell one time in three, DECAY 85–127, RELEASE 100–124 (several seconds), glide half the time,
    RESO 30–85; three oscillators at odd intervals (−24 to +24, fifths and tritone-ish steps) and wide detune, OSC2
    and OSC3 in MIX, RING, PM or FEED at random, each CHAOS 30 % and STRING 20 % of the time; the fourth off (the
    CPU); the matrix's rows 1.6 times deeper; slow LFOs; the delay on with long repeats; the chorus half the time
  - DRUMS: each drum detuned up to ±24 semitones, DECAY 70–100, TONE anywhere
  - every slot: a reverb SEND of 55–100, and while it runs the reverb's SIZE is 4.5 s (FX6's own values are left)
  - the notes last 3–8 steps (were 2–4)
- **Muted at the start**: the output is ramped to silence (10 ms, in `app_render`, after the scope's tap, so the
  picture still reacts to the sound). The top line says MUTED - PLAY: SOUND ON, the bottom PRESS ANY KEY - EXCEPT
  PLAY. **PLAY** turns the sound on (PLAY lit green, the top line PLAY: MUTE) and off again; it does not end it. Any
  other key, button or knob ends it.
- **Back to normal**: the slots' own sounds and edited marks come back. Every sequence is stopped as it starts and
  stays stopped after (the owner's second report; it first played them again). Notes that were sounding are released
  as it starts.
- **Fixed on the way**: OCT- + OCT+ put the octave back but left the slot marked edited, and did not apply the
  octave to the sound until the next change; now both are put back.
- **Owner's report (2026-12-09)**: the sounds are great and PLAY mutes and unmutes, but other keys did not end it.
  The likely cause: each frame worked out the whole picture (120 × 120 points, up to 64 iterations) while the render
  was busy with the strange sounds, so a frame was long on the FM-1, and the buttons were read once a frame as held: a
  press that came and went inside one frame was never seen (the harness's frames are instant, so its tests passed).
  Now the picture is worked out a few rows a frame (5 ms of rows, 48 iterations at most) and shown when whole, and the
  buttons and keys are read between the rows and between the screen's bands, every press remembered until the frame
  acts on it (`saver_poll`). The harness's `blip NAME K` holds a button for one read inside a frame; 27_saver uses it.
  Device build: image 269,844 B, RAM 90,584 B, pool 335,048 B.
- **Owner's second report**: other keys now ended it only while the sound was on; muted, they did not. The real
  cause, of both reports: the key did end it, but it started again in the same frame, muted. The end sets the idle
  timer to `plat_ms()`, the 10-minute check then compared it with the frame's start (`now`, a few ms earlier), and
  `now - active_at`, unsigned, wrapped to a huge number; the check's "nothing sounding" was also stale (it is not
  worked out while the screensaver runs). Whether it bit depended on the frame's timing. The check is signed now. The
  harness's `msdrift 1` moves `plat_ms()` on within a frame; 27_saver uses it, and fails without the fix. Also asked
  then: a sequence playing stays stopped after the screensaver (above).
- **Test 27_saver** (rewritten): it starts muted (the output's gain 0, PLAY dark), PLAY unmutes (gain 100 %, PLAY
  green, a recording with sound) and mutes again, a key ends it with the sound and edited mark as before, an edited
  slot stays edited, a playing sequence stops and stays stopped after, keys ending it muted or not while time moves
  within a frame (`msdrift`), and the 10-minute timer.
- **Confirmed** on the FM-1 (2026-12-09).

## Appendix N: LFO rates, the drums' step pages, LFO3, ENV3/ENV4 and 16 rows (2026-12-09)

### N.1 The LFOs' RATE (built, P7n)

- LFO1's and LFO2's RATE (IDs 11 and 105) run 0..200 (`LRATE_HI`) for 0.001 .. 100 Hz, evenly in octaves (`lrate_hz`:
  0.001 · 2^(v · 16.61 / 200), about 12 steps an octave, finer than the old 14.6 over a wider span). Below 0.1 Hz the
  value shows the period (`F_LRATE`: 10 S .. 1000 S), above it the rate (0.10 HZ .. 100 HZ).
- INIT is unchanged in sound: 121 is 1.04 Hz (old 64), 109 is 0.53 Hz (old 50). RANDOMIZE draws 40..117 (100 s ..
  0.9 Hz, the old draw's span and more on the slow side).
- Older presets keep their rates: `PRE_VERSION 9`, `pre_v8` (and `pre_v7`, `pre_to_v7` for older ones) move both
  values to the new scale with `lrate_from_old`; v1's saved sound as well. The matrix's RATE push (`MD_L1RATE`,
  `MD_L2RATE`) still works in octaves; the modulated rate is held to 0..200 Hz in the render.
- The CHAOS LFO is safe at 100 Hz: its Euler steps are capped at 16 a block and its state restarts on a blow-up
  (it goes round about 1 turn a cycle, so at 100 Hz it is a buzz).
- The chorus's RATE keeps the old scale (`lfohz_of`).

### N.2 The drums' step pages (built, P7n)

- With STEPS above 16, the top black keys after the eight drums choose which steps the white keys show: **F#5 (key
  25)** steps 17–32, **C#5 (key 20) or D#5 (key 22)** steps 1–16 (`DK_PAGE1`, `DK_PAGE2`, `fu.dpage`; `drum_page()`
  is 0 or 16, and always 0 with 16 steps or fewer). OCT+ and OCT- still turn the page (as before, but now through
  `fu.dpage`, not the octave's value). With 16 steps or fewer the keys say so and change nothing.
- The page key shown is half lit; a grey bar above the grid (SEQ, SEQ DRUM, REC) marks the 16 steps the white keys
  play. The page is not stored (it starts at 1–16).

### N.3 Room for LFO3/LFO4, ENV3/ENV4 and 16 matrix rows (the options)

Measured on the P7n device build:

| Resource | Left | What the additions would take |
| --- | --- | --- |
| RAM (.data+.bss) | ~7.7 KB of 96 KB | ~1.5 KB: two envelopes for 8 voices × 3 slots, two LFOs' state, 8 more rows' state |
| Pool | ~9 KB (the build wants 8 KB spare) | **fractal LFOs: 16 KB** (each LFO table is 2 × 256 floats, double buffered, × 4 slots) plus 2 KB of unfolded windows. Shape-only LFOs: 0 |
| Registry | **full**: 312 of 312 IDs used; 4 old v1 IDs free (6, 12, 13, 16) | ~8 values per fractal LFO, ~4 per shape LFO, 4–5 per envelope |
| A preset (store) | **46 B a preset** (4 presets in a 3,840 B object: 3,656 B used) | fractal LFOs 2 × (8 values + a 20 B window) = 72 B; envelopes 2 × 5 values = 20 B; 8 rows = 32 B |
| Flash for more bank objects | 20 KB (2 objects) | 3 presets an object would need 43 objects instead of 32: does not fit |
| CPU | peak 76 % (Appendix J) | LFOs and envelopes run per chunk: small. 16 rows double the matrix's per-voice work: probably a few %. Needs the FM-1's meter |

So, as asked in full (two more fractal LFOs, two envelopes, 8 more rows), **it does not fit**: the pool and the preset
are both short. What would fit:

- **A. LFO3 and LFO4 as basic shapes** (SINE, TRIANGLE, SAW, SQUARE, S&H, CHAOS: no window, no table), **ENV3 and
  ENV4** (ADSR, as ENV2), and **16 matrix rows on one page that scrolls** (SELECT moves through the rows, a scroll
  bar at the side). It needs a new preset layout (`FRB4`): the rows packed into 3 bytes (source 4 bits, destination 9,
  depth 8: 48 B for 16, 16 B more than now) and about 16 new values, 4 of them on the free v1 IDs: 12 more stored
  (24 B). 40 B of the 46 B, so it fits, with 6 B to spare. Older banks convert on load. New pages: LFO3, LFO4, ENV3, ENV4 (40 pages). New matrix sources: LFO3, LFO4, ENV3, ENV4.
- **B. Only 16 matrix rows** (scrolling, packed rows): small, low risk.
- **C. Fewer presets per slot** (24 instead of 32) to make room for full fractal LFO3/LFO4: still short of pool.

Scrolling the existing MATRIX page is simpler than a second page (one page to learn, no page added to the ring).

### N.4 Option A, as built (P7n2)

- **Registry**: ENV3 in v1's retired IDs (`P_E3A` = 6, `P_E3D` = 12, `P_E3S` = 13, `P_E3R` = 16: v1's sound reads
  them first, `pre_v1_rows`, then resets them); ENV4 (312–315), LFO3 (316–320: SHAPE, RATE, SYNC, DIV, RETRIG) and
  LFO4 (321–325) appended: `NPARAM` 326. None is a matrix destination (`MOD_NONE`). The factory draw is unchanged:
  ID 6 keeps FLT ENV's random range (one draw), the rest have none.
- **Preset**: `PRE_VERSION 10`, bank `FRB4`: 956 bytes (326 values, 8 windows, **16 rows of 3 bytes**:
  `pre_prow_t`, `pre_row_get`/`pre_row_put`: source 5 bits, destination 11, depth 8; the slot keeps `pre_row_t`),
  4 to a bank, 3,832 of 3,840 bytes. An FRB3 bank converts as it loads (`pre_from_frb3`: its version's steps, then
  `pre_n_ids`); an FRB2 bank as before (`pre_from_v4`, its rows unpacked). `pre_upgrade` (version 1: never read) is
  gone.
- **Settings**: unchanged (`SET_NG` 312 values; every global is below it).
- **Sources**: `MS_LFO3`, `MS_LFO4`, `MS_ENV3`, `MS_ENV4` (13–16; stored, appended). Rows 9–16 are not destinations
  (M1–M8 stay rows 1–8's depths: `SYN_DROWS`).
- **Synth**: LFO3/LFO4 per slot (`lx_*`): SINE, TRIANGLE, SAW, RAMP, SQUARE, S&H (a hashed value each cycle), CHAOS
  (Lorenz, rho 28, as LFO1's); RATE on `lrate_hz`, SYNC, RETRIG (NOTE, FIRST: `lx_restart`). ENV3/ENV4 per voice (`ex`,
  `xst`), stepped per chunk like ENV2, and only while a row reads them (`ex_on`). `voice_chunk` is flash code: no
  RAM code added.
- **Pages**: ENV3, ENV4 after ENV2; LFO3, LFO4 after LFO2 SETTINGS (40 pages; DRUMS has no ENV pages). LFO3/LFO4
  draw two cycles of the shape and a dot where it is; a page whose source no row reads says "NO ROW USES IT". A long
  LFO on them says they are on when a row uses them. MATRIX shows 8 of the 16 rows (`fu.mtop`) with a scroll bar.

### N.5 The matrix's SOURCE order, ENV + GLO, wider ZOOM (2026-12-09)

Built (P7n3):

- **SOURCE order** (`matrix_turn`, `C_MSRC`): OFF, VEL, KEY, PRESS, ENV1–ENV4, LFO1–LFO4, WHEEL, RAND, then ARP, SEQ1,
  SEQ2 (the request leaves them out; kept, after RAND). Only the knob's order: the stored `MS_*` numbers are unchanged.
- **No boot randomize**: the FRB3 banks convert on load (N.4), so nothing needed it. ENV + GLO does
  it by hand.
- **ENV + GLO** (`fu.rndall`): the second of the two pressed asks, over any page; PLAY → `randomize_all` (every bank
  of every slot drawn with `slot_factory`, each preset's name put back, `pre_seal`, written; every slot loads its
  preset again, unsaved edits go); any other button or a key → "PRESETS KEPT" (the key is swallowed until let go:
  `fu.key_eat`). Neither press does its own thing at release. SAVE held at power-on (Appendix D) stays: new names too.
- **Always on**: `lfo_on` is always 1; ENV2 (as ENV3/ENV4) is worked out only while a row reads it (`row_uses`). ENV
  and LFO have no long press (`has_long`); they light dim while a row uses ENV2–4 or an LFO. The registry's
  `P_ENV2_ON`, `P_LFO1_ON` and `P_LFO2_ON` stay (stored), unread. ENV2's page says when no row uses it.
- **ZOOM out**: `fr_zoom_min` lets a basic shape (SINE .. NOISE) go to -48 (2^-3: 8 cycles in the window;
  `fr_raw` folds the phase so it is exact), for the LFO, ARP and SEQ windows (`zoom_lo`). An oscillator's stays at 0
  (more cycles in its table would only be octaves up). Presets saved with a negative ZOOM load in older firmware's
  check as bad windows and are reset; this firmware accepts down to `FR_ZOOM_LO`.

### N.6 Less CPU (2026-12-10)

**What costs what.** A host benchmark of `synth_render` (8 voices, 4 table oscillators each, a 256-frame block; the
host's times are not the device's, but their proportions guide) gave: nothing playing 5.1 µs; each voice about 1.9
µs (ENV1, the filter, the mix) plus 1.15 µs for each oscillator; the effects little; **ENV3 and ENV4 on: nothing
measurable** (they step once a chunk, 32 samples, and only while a row reads them); 16 matrix rows +4 %. **A table
fade cost +55 %** (61 → 96 µs): while a table fades in, each sample read both mip levels of both tables. N.5 made
LFO1 and LFO2 always on, so every preset's LFO rows on a window (the curated LFO2 → OSC:X and LFO1 → OSC:MORPH among
them) now move it, and a window moved every frame keeps its oscillators fading all the time. That, more than the
envelopes, is the likely cause of the meter's rise.

Built (P7n4):

- **The fade on one level** (`tab_chunk`): each table read at the nearer level of its pair only (the brighter while
  `wl` < 0.5, where it is clean, else the darker), so never past Nyquist: the fade's cost +55 % → +15 %.
- **A level all but weightless skipped**: outside a fade, `wl` < 1/8 reads the brighter level alone, > 7/8 the darker
  alone (−4 %).
- **Silent slots** (`slot_chunk`): a slot with no voice and past its tails (the same test that skips `slot_out`)
  works out its clock, LFOs and matrix (the screen and the windows read them) but not its effects' values: nothing
  playing 5.1 → 2.9 µs.
- **LFO4 and ENV4 gone**: `SYN_LX` and `SYN_EX` 1; their pages removed (ENV 3 pages, LFO 5; 38 in all); SOURCE turns
  through OFF, VEL, KEY, PRESS, ENV1–ENV3, LFO1–LFO3, WHEEL, RAND, ARP, SEQ1, SEQ2. `MS_LFO4` and `MS_ENV4` stay as
  stored numbers: a row reading one loads as OFF. Their IDs (312–315, 321–325) are OLD, free for a later use.
- With 8 voices of 4 oscillators the host's block went from 96 µs (fading) / 61 µs (steady) to 68 / 55 µs.

### N.7 LFOs on by the matrix, stranger factory sounds (2026-12-10)

Built (P7n5):

- **LFOs on by the matrix**: `lfo_on` (LFO1, LFO2) and the new `lx_on` (LFO3) are `row_uses`; an LFO that is off
  reads 0 and its CHAOS attractor isn't stepped. An LFO's own page keeps it running while open (`app_frame`), so its
  picture moves; with no row it is still heard nowhere. (The saving is small: a row that reads an LFO still moves what it
  moves; the window rows were N.6's cost.)
- **Row 1 VEL -> AMP +50 %** in every FRACTAL sound drawn (the factory set, ENV + GLO, RANDOMIZE, the screensaver):
  ENV1 -> AMP would not answer velocity (ENV1 is the same at every velocity), so the row reads VEL, as the request
  means. The DRUMS have their own VELO. Saved presets keep their rows until drawn again (ENV + GLO).
- **Stranger with the number** (`pre_randomize`'s weird, 0..100 = preset 1..32): after row 1 and the 1-2 curated
  rows, `round(7 q^2)` rows more (q = weird / 100: none up to preset 8, 2 at 16, 4 at 24, 7 at 32) from random
  sources (ENV1-3, LFO1-3, RAND, KEY, VEL, ARP, SEQ1) to random destinations (pitch, filter, AMP, PAN, WARP, the
  delay, the LFOs' rates, the oscillators' levels and windows; the drums: their tracks and the bus), depths 10-40 %
  up to 25-100 %; a pitch row a third as deep. Past preset 16 the oscillators heard more and more often RING, PM or
  FEED. LFO3's SHAPE and RATE and ENV3's times are drawn. RANDOMIZE draws as strangely as its preset's place.
- **The screensaver**: row 1 VEL -> AMP, then 9-14 rows (the drums 6-10) from random sources to random destinations,
  45-100 % deep; LFO1-3 at 180 s .. 2.4 s a cycle; ENV2 and ENV3 slow (attacks and releases long).

## Appendix O: LFO3's window, the LFO pages' knobs, SAVE to HOME, GLO2's meters (2026-12-10)

The CPU peaked at 73 % with all four slots playing on Appendix N.6/N.7's firmware (P7n4's lighter render: down from over 100 %).

Built (P7o):

- **SAVE goes back to HOME**: a save that worked (the SAVE page's, or a long SAVE) opens HOME1 (`save_to`).
- **The LFO pages' knobs** are the oscillators': K1 FUNCTION, K2 ZOOM, K3 X, K4 Y (`LWAVE4`). ARP and SEQ keep
  theirs (ZOOM, X, Y, FUNCTION).
- **LFO3 as LFO1 and LFO2**: a window (`V_LFO3`, appended: the views' numbers, kept in the settings' sketches, don't
  move; the settings keep 8 windows' drawings, `SET_NSK`, so LFO3's drawing lasts until power-off), a table LFO in the
  synth (`SYN_NLFO` 3: the `lx_*` shapes are gone), CHAOS, a long SEL editing its window, and an **LFO3 SETTINGS**
  page (RATE, SYNC, RETRIG, PHASE). 39 pages. Its RATE and PHASE are slot destinations (`MD_L3RATE`, `MD_L3PH`), its
  window's values the matrix's (after LFO2's: 128 destinations), its division a DISC value, CC 78 its RATE.
- **The registry**: no ID was free, so LFO3's window takes the IDs N.6 left OLD: ZOOM, X, Y, DETAIL, MORPH at 312-316
  (ENV4's and LFO3's SHAPE), MORPH2, EDGE, FUNCTION at 321-323 (LFO4's first three), PHASE at 325; 324 is OLD
  storage. RATE, SYNC, DIV and RETRIG stay at 317-320 (RATE now has LFO2's random range).
- **The preset**: a preset has room for 8 windows and a bank 8 bytes spare, so LFO3's 20-byte window is kept in the
  preset's val[] at its own 8 IDs and 324 (SC_VIEW values hold nothing else; `w5_get`/`w5_put`, bytes 14-15, the
  always-0 `rsv2`, left out). `PRE_VERSION 11`; a version-10 preset converts as its bank loads (`pre_v10`): LFO3's
  SHAPE becomes its FUNCTION (SINE, TRIANGLE, SAW; RAMP a SAW half a turn on; SQUARE; S&H a STAIRS; CHAOS), RATE,
  SYNC and RETRIG kept, PHASE 0. Older layouts go through `pre_n_ids`, which now writes LFO3's default window.
- **The pool**: a third LFO window is about 9.5 KB (its `wrt_t` in each slot 2.3 KB, its unfolded values 1 KB, its
  table). Found: the LFO tables int16 and single-buffered (`fz_lfo`: 16 KB of floats double-buffered for two LFOs →
  6 KB for three; the render reads one value a chunk, so a table rewritten under it gives at most one chunk's value
  between the old curve and the new), and `fz_raw` (2 KB) in RAM, sharing it with the old-preset buffer `fz_v4`
  (912 B; never in use together). The build's 8 KB spare is kept (8,348 B).
- **An LFO window's CHAOS kept on load**: `slot_sanitise` reset any small window whose function was past the
  window's list, CHAOS included; an LFO's CHAOS now stays.
- **GLO2's meters**: the names are gone; each slot's column is a meter of its output in its colour (−48 .. +6 dB,
  falling 30 dB a second; white past full scale), its peak held a second (then falling 20 dB a second) and shown in
  dB below. The render keeps each slot's peak after LEVEL and PAN (`syn_st.out_pk`: one compare a chunk), the main
  loop takes it each frame (`vu_frame`); the page redraws 30 times a second. The levels stay on K1-K4.
- **The harness's path counters** (`n_full`, `n_slide`, `n_refin`) count the edited slot's windows only: slot 2's
  new random preset 1 (a STRING with LFO1 → MORPH) rebuilds its picture all the time, as any such sound did before.

## Appendix P: SysEx, the web editor and librarian, the SEQ page's knobs (2026-12-10)

Built (P7p):

- **The SEQ page's knobs** are K1 FUNCTION, K2 ZOOM, K3 X, K4 Y (`LWAVE4`, as the LFOs' and the oscillators').
  The ARP page keeps ZOOM, X, Y, FUNCTION. DRUMS' SEQ pages are their own and did not change.
- **The SAVE page**: K1 runs past preset 32 to three SYSEX places: **SX SND** (this sound, under the name on the page),
  **SX SLOT** (the slot's 32 stored presets) and **SX ALL** (all 128). SAVE there sends them over USB as SysEx,
  a progress bar showing; with no computer reading it says NO COMPUTER and sends nothing. A bulk goes at up to 4 frames
  a screen frame while fm1-base's queue has room (`plat_sysex_room`), each preset read from its bank as it goes;
  it stops if the USB session changes or nothing moves for 3 s.
- **Receiving** (`APP_SYSEX`, `app_sysex`): a whole preset (DUMP) for preset 0 becomes the slot's working copy
  (unsaved, SAVE lit); for 1..32 it is written into that slot's bank. A bulk sent back therefore restores every preset
  in place. The preset must be this firmware's (`FRP1`, `PRE_VERSION 11`, its CRC good, older versions converted by
  `pre_v10`) and of the slot's engine (a DRUMS preset only into slot 4). Nothing is taken while the SAVE-held
  remake runs (`bu_held`).
- **Live edits from a computer**: SET (a value, or a global with slot 7F), VIEW (a window's 20 bytes), FUNC (a window's
  function with its defaults, as K1), ROW (a matrix row), NAME, STEPS (the 64 bytes of steps or drum hits). Each acts
  as the knob would (`param_changed_s`, `slot_apply`, `drum_publish`/`rec_publish`) and marks the slot edited.
  LOAD and STORE load or store a preset as PRESET and SAVE do.
- **The protocol** (the code: "SysEx: presets to and from a computer" in `app.c`; the editor's copy:
  `web/editor/fractal.js`). Frames are `F0 7D 46 52 cmd body sum F7`: 7D is the non-commercial ID, 46 52 "FR"
  (fm1-base uses 7D 4C and 7D 53 52 for its own); sum = the body's bytes added, & 7F. Numbers are 7-bit bytes, the
  lowest first (`id14` two, `v21` three: a 16-bit two's complement value). A preset's 956 bytes go in two parts of 478,
  each packed 7 to 8 (a group's first byte holds its seven top bits): 558 bytes a frame, under fm1-base's 640.

  | cmd | name | body | answer |
  | --- | --- | --- | --- |
  | 01 | HELLO | — | INFO |
  | 02 | INFO | proto, PRE_VERSION id14, NPARAM id14, preset size id14, slots, presets, edited slot, then each slot's engine, preset, edited | |
  | 10 | GET | slot, n (0 the working copy, 1..32 a stored preset) | DUMP ×2 |
  | 11 | BULK | slot, or 7F for all | DUMP ×2 per preset, END |
  | 12 | GLOBALS_GET | — | GLOBALS |
  | 13 | NAMES_GET | slot | NAMES |
  | 20 | DUMP | slot, n, part (0/1), parts (2), packed 478 bytes | (in) ACK after part 1 |
  | 22 | GLOBALS | count, then id14 and v21 each | |
  | 23 | NAMES | slot, 32 × 16 letters | |
  | 30 | SET | slot (7F: a global), id14, v21 | ACK on an error only |
  | 31 | VIEW | slot, window (PW_*), packed 20 bytes | ACK on an error only |
  | 32 | ROW | slot, row 0..15, source, destination id14, depth+100 id14 | ACK on an error only |
  | 33 | NAME | slot, 16 letters | ACK on an error only |
  | 34 | STEPS | slot, packed 64 bytes | ACK on an error only |
  | 35 | FUNC | slot, window, function | ACK on an error only |
  | 40 | LOAD | slot, n | ACK |
  | 41 | STORE | slot, n | ACK |
  | 50 | ACK | the command, status (0 OK, 1 FRAME, 2 ENGINE, 3 VERSION, 4 BUSY, 5 FLASH, 6 RANGE), slot, n | |
  | 51 | END | count id14 | |

- **Memory**: the frames are built in the RAM union `fz_scr` (`sx[642]`, beside `fz_raw` and `fz_v4`, never in use
  together), a received preset in `pre_tmp`, a sent one through `BK` (the bank buffer): a few small statics only.
  The unity build puts fm1-base's USB code beside the app, whose own SysEx statics are `sx_*`, so FRACTAL's are
  `frx_*`.
- **The web editor and librarian** (`web/editor/`: `index.html`, `editor.js`, `fractal.js`, `style.css`, and
  `fractal_data.js`, which the harness writes from the firmware's own tables: `build/host/sim host/web_data.txt
  web/editor`; `run.sh` fails if the committed copy is out of date). Chrome or Edge (Web MIDI with SysEx).
  - **Editor**: every value of a slot's sound on one page, grouped as the FM-1's pages are (a card per page, its
    switch in the corner, values on other pages under MORE), in the FM-1's own words and units (the value texts come
    from `par_fmt`). The windows have FUNCTION, ZOOM, X, Y, DETAIL, MORPH, MORPH2 and EDGE, named as the function
    names them, with values that can be typed for fine moves; ETCHSKETCH is drawn with the mouse. The oscillators'
    PITCH, DETUNE and MODE are a table, the matrix 16 rows, the steps 32 notes with velocities, the drums an 8 × 32
    grid and per-drum tables. Globals are marked EVERY SLOT. With LIVE on each change goes out as it is made (SET,
    VIEW, FUNC, ROW, NAME, STEPS); with FOLLOW on the slot is read back every 1.5 s, so knobs turned on the FM-1 show.
    Get sound, Send sound, Store, and a sound as a .syx file.
  - **Librarian**: all 128 names (NAMES_GET at connect), every preset from the FM-1 (BULK 7F), a library saved as or
    opened from .syx files, presets swapped by dragging (within the same kind of slot), Send changed or Send all (one
    DUMP at a time, each after the last one's ACK), a preset opened in the editor.
- **Tests**: `34_sysex` (HELLO, a bad sum, LOAD, GET → a file → sent back, SET of a value, a global and a bad ID, NAME,
  ROW, VIEW, FUNC, STEPS, STORE, NAMES, GLOBALS, BULK of all 128 into one file, the SAVE page's three SYSEX places and
  their screens, no computer, a DRUMS round trip); `host/sysex_check.js` (node, run by `run.sh` when node is there):
  the editor's codec reads all 128 presets of the firmware's bulk, every CRC good, and makes the same frames again
  byte for byte; a changed and sealed preset reads back. The sim's new commands: `sysex`, `sysex_file`, `sysex_log`,
  `usb on|off`, `webdata`.

## Appendix Q: the librarian's bulk, Program Change 128, PLAY ALL (2026-12-10)

Built (P7q):

- **The bulk**: fm1-base's SysEx ring is 128 USB-MIDI packets (384 bytes), less than a dump frame (558), so
  `frx_frame`'s wait for room for a whole frame never ended and it gave up after 3 s ("NOT READ"). It now sends one
  frame a screen frame once the ring is empty (`plat_sysex_queued`), the send waiting a few ms for the computer to take
  the rest: 128 presets in about 5 s. The harness's ring is now 384 bytes too (it had 4 KB, which hid this).
- **PROGRAM** (GLO5, `P_MPC`): **128** (`PC_128`, the old ON's value, so a stored ON becomes it): Program Change n on
  any channel loads slot n / 32's preset n % 32 + 1 and makes it the edited slot (`slot_edit`, ALGO's code);
  **SLOT** (`PC_SLOT`): Appendix M's per-slot behaviour; **OFF**. With 128 or SLOT a preset picked with PRESET sends
  its Program Change (`pc_out`, no longer tied to CC IN + OUT); one received is not sent back.
- **GLO held + PLAY** (`glo_play`, `seq_all`): every slot's sequence from step 1 together (`EV_SEQ_ALL` with all four;
  on CLOCK FOLLOW each starts on the master's clock); with all four playing, all stop. GLO's release does nothing.
- **SysEx** (protocol 1, added): 36 TRANSPORT (slot, op: 0 stop, 1 play, 2 all from step 1, 3 all stop), 37 NOTE
  (slot, note, velocity; 0 off: played as a key, KEY LOCK snapping it, `frx_qn`/`frx_qs` remembering what each held
  note became; a DRUMS slot takes the drums' MIDI notes), 38 RANDOMIZE (slot, 0 draw or 1 undo within 3 s: the FM-1's
  own `randomize`, the slot becoming the edited one; always ACKed). INFO ends with a byte of the sequences playing.
- **The web editor**: a PRESET list (Program Change, or LOAD with PROGRAM OFF); following the FM-1's Program Changes
  and its edited slot; a bar at the bottom with PLAY/STOP, PLAY ALL, STOP ALL, LATCH and KEY LOCK (sent whether or
  not LIVE is on), a 3-octave keybed with octave and velocity (the computer's keys too), the 8 drums as pads on slot
  4; Randomize and Undo.
- **Tests**: `35_play_pc` (GLO + PLAY both ways, PLAY alone, Program Change 128 in and out, on an unused channel,
  SLOT in and out, TRANSPORT, NOTE with and without KEY LOCK, RANDOMIZE and its undo); `34_sysex`'s bulk at the
  ring's real pace.

---

## Appendix R: 96 named factory sounds, drawn STEPS, the README (2026-12-10)

Built (P7r):

- **The named sounds** (`app/factory.c`, included by app.c after `clampi`): `FAC_SOUND[3][32]`, each a recipe
  `NAME|KEY=VALUE ...` of changes from INIT, read by `fac_named` (the keys are listed at the top of the file: HOME's
  values, the three envelopes, filter, effects, ARP, SEQ, LFO settings, each oscillator's LEVEL/PITCH/DETUNE/MODE,
  any window's field as `<window><letter>`, matrix rows `M=SRC>DST:depth`, and `VEL` for row 1's VEL -> AMP depth,
  50 unless given, 0 for none). Names of lists are the registry's own (`SAW`, `LOW24`, `1/16`, `UP-DOWN`; `_` for a
  space). A token that doesn't read counts in `fac_bad` (the harness's `expect fac_bad 0` makes all 96).
  - Slot 1, traditional: GRAND PIANO, ELECTRIC PIANO (PM pairs, ENV2/ENV3 on the modulator levels), CHURCH ORGAN
    (WEIERSTRASS base 2 and 3: octave and twelfth stacks), JAZZ ORGAN (sine drawbars, percussion, Leslie-like
    LFOs), NYLON and ACOUSTIC GUITAR, CONCERT HARP, PIZZICATO, HARPSICHORD, SITAR, FINGER and UPRIGHT BASS (STRING),
    FLUTE, PAN FLUTE (sine, breath noise, vibrato), CLARINET (square, low-pass), OBOE (thin pulse, band-pass),
    TRUMPET, FRENCH HORN, BRASS SECTION, TENOR SAX (saws with ENV2 on the filter), STRING ENSEMBLE, SOLO CELLO,
    CHOIR AAHS, MUSIC BOX, VIBRAPHONE, MARIMBA, CELESTA, KALIMBA, TUBULAR BELLS (PM at 3.5:1), STEEL DRUMS,
    ACCORDION, HARMONICA.
  - Slot 2, classic synthesizer sounds: HOOVER BASS (detuned saws and a PWM square, pitch swoop, glide, deep chorus),
    TRANCE SUPERSAW, ACID BASS, ACID SEQUENCE (the SEQ on), REESE BASS, WOBBLE BASS (LFO1 synced 1/8 on CUT), FAT
    LADDER BASS, DEEP BASS (two octaves down, saws and a square, LOW24 at 913 Hz: the owner's example), SUB BASS, FM
    BASS, SYNC LEAD (ENV2 on the saw's SYNC), PORTAMENTO LEAD, UNISON LEAD, PWM PAD, SWEEP PAD, GATED PAD, STRING
    MACHINE, POLY BRASS, JUMP BRASS, FM BELL, BELL ARP (the owner's example: ARP UP-DOWN 1/16, 8 steps; ATTACK 0,
    DECAY 172 ms to SUSTAIN 15 %, RELEASE 565 ms), CHIPTUNE ARP, SPACE ARP, BERLIN SEQUENCE, SYNTH PLUCK, RAVE STAB
    (a fifth and octaves on each key), HOUSE ORGAN, LASER ZAP, SYN TOM, SINE WHISTLE, TAPE FLUTE, FUNK CLAV.
  - Slot 3, weird and wonderful: built on the fractals and attractors (MANDELBROT CHOIR, JULIA DRIFT, BURNING SHIP,
    STRANGE ORBIT, CHAOS ENGINE, CANTOR STAIRCASE, BLANCMANGE, WEIERSTRASS WIND, ROSSLER BELLS, FRACTAL SEQUENCE,
    FRACTAL STORM, INFINITE ZOOM: ENV3 zooms the window in while the note sounds) and on the oscillators acting on
    each other (RING MOD ROBOT, FEEDBACK LOOP, BOWED METAL: noise FEEDing a STRING, WARP DRIVE), with 4 to 9 matrix
    rows each from LFO1-3, ENV2, ENV3, RAND, KEY, PRESS and WHEEL.
  - The harness keeps preset 17 INIT and the drums' preset 1 the first kit, as before. Slot 4 is unchanged.
- **Where they come from**: `slot_factory(p, g, n, drawn)`: the first run, a missing bank and SAVE at power-on make
  the named sounds; ENV + GLO, then PLAY (`randomize_all`, `slot_banks_make`'s `keep_names`) still draws random
  sounds under the names. **`FAC_GEN` 3**: an FM-1 updated from an earlier FRACTAL remakes every bank on its first
  start (as Appendix H's did), saved presets too: the README tells the owner to keep a library file first.
- **STEPS**: `P_ASTEPS` and `P_SSTEPS` have no registry random range now; `pre_randomize` (not RANDOMIZE's sound-only
  draw, which leaves the ARP and SEQ) draws each from 4, 8, 16, 32 (ARP mostly 8 and 16, SEQ mostly 16). The
  drums' factory kits keep their own steps (JULIA SHUFFLE's 12: a pattern, not a draw).
- **Checked on the host** (a script rendering each of the 96 at C4, chords for the ARP ones, PLAY for the SEQ ones):
  every one sounds at its note (the OCTAVE -2 basses at C2, the OCTAVE 1 bells at C5), none clips (peaks 0.1-0.47),
  and LEVEL and COMP balance them within about 0.015-0.09 RMS (the plucked STRINGs and band-pass sounds were the
  quiet ones; SWEEP PAD's filter started closed). How they sound is for the owner's ears; the CPU of the 4-oscillator
  ones (ELECTRIC PIANO, JAZZ ORGAN, TRANCE SUPERSAW, RAVE STAB, UNISON LEAD, METAL RAIN, FEEDBACK LOOP, BEE SWARM,
  FRACTAL STORM) and the CHAOS ones for the owner's meter.
- **README**: the presets section lists the 96, the upgrade note says how to keep saved presets with the librarian,
  and the web editor section describes the PRESET list and Program Change both ways, Randomize/Undo, the transport
  bar, the keybed and the computer keys, the pads; new screenshots (BELL ARP in the editor, a kit, the librarian).
- **Tests**: `36_named` (all recipes read, 1,000 draws' steps, names, DEEP BASS's OCTAVE and filter, BELL ARP's ARP
  and envelope, a slot 3 sound's rows); `32_weird` (preset 1 and 32 now named sounds), `5_foundations` and
  `8_presets` (`banks_made` 3).

## Appendix S: a drawn drum sequence, LFO SYNC RATEs, GLO6 SCOPE, the key in the header (2026-12-10)

Built (P7s):

- **A new drum sequence** (`drum_seq_random`): a long SEQ on DRUMS' SEQ SEQUENCE or SEQ DRUM page (`has_long`). Every
  track's steps are cleared and its ROTATE 0. KICK: EUCLID on every beat (4 steps; its HITS worked out against the
  sequence's DENSITY by `drum_euclid_for`, else RECORD), or RECORD: the beats, 1 and 3 with a push (step 11), or the
  beats and step 15. SNARE: EUCLID an eighth of the steps rotated 4 (the backbeat), or RECORD steps 5 and 13 as
  accents, sometimes a ghost note on 8 or 16. The others are blank (RECORD, no steps; by track 15 % for the closed hat
  to 60 % for the tom), EUCLID (12 to 75 % of the steps, a random ROTATE) or a fractal (a random function, ZOOM and
  X); none of them heard: the closed hat on the offbeats. Undone by another long SEQ within 3 s (`fu.drnd_at`, the
  same `pre_undo` as RANDOMIZE). STEPS, RATE, DENSITY, SWING and the kit stay.
- **The LFOs' SYNC RATEs** (`SYN_LDIV_NAME`/`SYN_LDIV_BEATS`, 15 steps: 32 BAR, 16 BAR, 8 BAR, 4 BAR .. 1/32, 1/64;
  `F_LDIV`). The ARP, SEQ and delay keep `SYN_DIV`. The stored index moved 3 on: `PRE_VERSION 12`; `pre_v11`,
  `pre_v10`, `pre_from_frb3` and `pre_from_v4` move an older preset's (`pre_ldiv`; LFO3's only where it had one),
  the banks and SysEx convert as they load, and the web editor converts a version-11 library as it opens it
  (`Preset.upgrade`, `ldiv` in `fractal_data.js`).
- **GLO6 SCOPE** (page 39 of 40): K1 CHANNELS (L+R, L/R), K2 LISSAJOUS (OFF, ON), K3 TIME (AUTO, 1 CYCLE, 4 CYCLES,
  0.5/1/2 MS a division), K4 GAIN (AUTO, 0, +6, +12, +24 dB), kept in the settings object (`scope[4]` after `col`;
  an older object ends before it: all AUTO/off) and used by every scope (HOME1-3 too). The page draws the scope over
  the whole main area. The tap keeps L and R (`scope_l`, `scope_r`; 16 bits each); `draw_scope` copies them at 8
  bits scaled to their peak (the same 2 KB as the old 16-bit mono copy). L/R: L in the upper half green, R in the
  lower half amber, one gain. LISSAJOUS: X = L, Y = R a quarter of the held (or last) note's period later (440 Hz's
  with none), a line from sample to sample with a halo; triggered as the waveform, so a held note's figure stands
  still. The two controls added are TIME and GAIN.
- **The key in the header**: the root and scale in FONT_B white only while the edited slot's KEY LOCK is on; else not
  drawn (the tempo stays, small and white).
- **Memory**: RAM .data+.bss 97,224 of 98,304 B (1,080 B left: the stereo tap's 2 KB). Anything further needs RAM
  found first.
- **Tests**: `37_scope_drums`; `6_ring`, `14_slots`, `25_clock` for the 40-page ring.

## Appendix T: songs, and RAM back from the settings (2026-12-10)

The owner's request: "a song page for each slot which would be a list of presets followed by how many bars are
played ... if song mode is active then the sequence would change to the next ... and loop that sequence for the
chosen number of bars, allow the option for blank sequence for a number of bars too. Global and play would start all
songs from the beginning at the same time if song mode is active for that slot ... perhaps ... chain presets for a
number of bars instead of having multiple sequences for each preset". Chaining presets costs no preset memory: a
preset already holds its sequence (RECORD steps or the fractal's), so a song is only a list of preset numbers.

Built (P7t):

- **RAM first.** `settings_load`'s union and `settings_save`'s struct were static (about 1.3 KB each); both now use
  `fz_io` (the bank buffer, never kept across frames: the settings are written only after bank work ends, never while
  a backup holds it, `bu_held`). 2,592 B of RAM back: with the songs, about 3.3 KB left of 98,304 (worked out from the sizes;
  the owner's device build gives the real number).
- **The songs** (`song[NSLOTS][SONG_N]`, `song_on[NSLOTS]`: 260 B, plus `sg[]`, the playing state, about 48 B): 32
  entries a slot, each `{pre, bars}` (pre 0 END, 1 REST, 2.. preset 1..32; bars 1..64). Kept at the end of the
  settings object (`song_on` then `song` after `scope`: `SET_SONG`, `SET_SIZE` 1,556 B of 3,840); an older object
  ends before them (no songs). No registry ID and no store object is used.
- **SEQ SONG** (`PG_SONG`, page 9 of 41: the SEQ group's third page; DRUMS has it too): K1 ENTRY (up to the END
  after the last), K2 PRESET (END, REST, 01..32; from END the first detent is the slot's preset), K3 BARS (fast
  turns 4 at a time), K4 SONG (OFF, ON). The list shows 8 entries (number, preset and name, bars), the playing one
  marked with a progress bar. A long SEQ copies the entry in after itself (`song_ins`), a long REC deletes it
  (`song_del`).
- **The render** (synth.c): each slot keeps the tick its sequence started from step 1 (`seq_t0`), a tick at which it
  plays step 1 again (`seq_at`; silent until then) and a count of its starts (`seq_gen`), published as `song_tk` and
  `song_gen` (`seq_begin`: PLAY, long PLAY and GLO + PLAY's `restart_all`, MIDI Start and Continue). `seq_due`
  replaces the sequence's `clk_step` test. New event **EV_SEQ_AT** (a: the bar from the start, 16 bits); EV_SEQ_PLAY's
  b 1 (a song's start) waits for the clock's next bar line when another slot is on the clock.
- **The main loop** (`song_frame`, each frame unless `bu_held`): a new `song_gen` finds the entry from `song_tk` (a
  Song Position from a MIDI master included); otherwise a step before the entry's end (at least 60 ms, at most a
  beat) the next entry's preset is loaded (`slot_from_preset` + `slot_took`: the ARP keeps its notes, the settings
  aren't written, a Program Change goes out with PROGRAM on) and EV_SEQ_AT sent. A REST sets `syn_par.seq_on` 0
  (`slot_apply` reads `sg[].rest`). The same preset as the entry before is not reloaded (edits kept). PLAY,
  GLO + PLAY and long PLAY load entry 1 before they send their events (`song_start`).
- **Fixes from the code review**: the ARP's and SEQ's swing gate lengths follow the clock's step (`seq_n`, `arp_n`)
  as `grid_n` times them (the pattern's step swapped long and short every cycle with an odd STEPS); leaving a slot
  (ALGO) turns its LFOs off unless a row reads them (its LFO page had kept them on).
- **Limits**: a new preset's tables are rebuilt as the entry starts, so its first notes may come from the old
  waveform (the usual crossfade); dotted RATEs start step 1 on the bar line, then follow the clock's grid.
- **Tests**: `38_song` (entries, REST, the loop, step 1 at each entry, GLO + PLAY, the bar-line start, long SEQ and
  REC, kept over a reboot); `6_ring` and `18_drums` for the third SEQ page, every `expect page` past 8 moved on.

## Appendix T.2: a sequence library and the song's sequences (2026-12-11)

The owner: "currently the song mode works well, but i have to save the same sound to multiple presets". The design
agreed: presets keep their sequence; each slot gets 16 more (a library); a song entry names a preset (or SAME: the
sound kept) and a sequence. Then: "make it so that k3 SEQ can choose between any of the other presets sequences as
well as the extra 16, when the current presets sequence is chosen that sequence column displays own instead of
P1-P32 or S1-S16".

Built (P7t2):

- **A sequence** (`sq_rec_t`, 119 B): the recorded steps (`rec`, 64 B), the SEQ window (20 B) and its values by
  `sq_ids` (FRACTAL 7: STEPS, RATE, RANGE, DENSITY, GATE, KEYS, SOURCE; DRUMS 35: STEPS, RATE, DENSITY and each
  track's FUNCTION, ZOOM/HITS, X, ROTATE). `sq_from_pre`/`sq_from_slot` take one, `sq_to_slot` puts one over the
  slot (the sound untouched).
- **The library**: two new store objects, `OBJ_SEQ0` 34 (slots 1-2) and 35 (slots 3-4), at the free pairs 0x98000
  and 0x9A000 (`sq_bank_t`: magic `FRQ1`, size, count, 2 x 16 records: 3,816 of 3,840 B). Read through `fz_io` when
  needed (`sq_bank_read`); a missing or bad object reads as empty. A P place is read from its preset's bank
  (`sq_read`). They join the backup (`APP_BACKUP_VERSION` 3, `APP_BACKUP_VERSION_MIN` 2: an older backup restores
  an empty library). One free pair is left (0xDE000).
- **The slot's current sequence** (`sq_cur[slot]`: OWN, P01..P32, S01..S16): a preset load sets OWN; RANDOMIZE and
  the undos keep it (`pre_keep_seq`); saving the preset makes it OWN.
- **SEQ SONG**: K1 ENTRY, K2 PRESET (END, REST, SAME, 01..32: `SONG_SAME` 34 keeps Appendix T's stored codes), K3
  SEQ (P01..P32, S01..S16, `song_seq[slot][entry]` kept after the songs in the settings: `SET_SQ`, `SET_SIZE` 1,684
  B; an older object reads OWN), K4 BARS. A sequence equal to the entry's own preset's is stored and shown as OWN
  (`sq_canon`; SAME's own preset is the nearest entry above that names one, `song_own`). A long SEQ turns the song
  on and off, a long SEL copies the entry, a long REC deletes it. `song_enter` loads the preset (not for SAME, nor
  the one already loaded), then the sequence when it differs from `sq_cur`.
- **SEQ LIBRARY** (`PG_SEQLIB`, page 10 of 42): K1 SEQUENCE picks a place and the page draws it (notes by pitch, the
  window's steps, or the drums' 8 tracks; `IN USE` for the current one). A long SEQ loads it over the sound (again
  within 3 s: undone, `fu.sl_at`); SAVE stores the slot's sequence in an S place (a P place: save the preset).
- **Memory** (worked out from the sizes): RAM about +270 B (`song_seq` 128, the page's record 119, `sq_cur` 4, the
  page's state), so about 3 KB left; no pool, no RAMTEXT; the settings object grows 128 B.
- **Not yet**: SysEx and the web editor don't carry the library or the song's sequences.
- **Tests**: `39_seqlib` (SAVE into S01, P places refused, a long SEQ load and its undo, SAME + S01 in a song, OWN
  shown on P17, kept over a reboot, the drums' own places); `38_song` for the new knobs; `6_ring` and `18_drums`
  for the fourth SEQ page; every `expect page` past 9 moved on.

## Appendix U: a battery gauge in the header (2026-12-11)

The owner's build warned that fm1-base's `supply_t` (device/main_fm1.c) was unused: it is the supply's timer, used
only for an app built with `APP_BATTERY_RAW`. The owner: "use that variable and show the battery reading as a small
white rectangle on every page with the inside filled with green representing the battery level and changing to red
when the battery is low. it should be the same size as the bpm displayed at the top right of every page and just
below it on the right".

Built (P7u):

- `APP_BATTERY_RAW` in app.h builds fm1-base's `plat_battery_raw` (ADC channel 3's slow average, in counts; the
  stock bars' thresholds 531 / 561 / 591) and `plat_battery_charging` (the chip's power registers, read twice a
  second through `supply_t`: 0 on the cell, 1 5 V, 2 charging; fm1-base says these registers are not yet measured
  on an FM-1). The warning goes.
- `draw_top` draws `draw_battery` under the slots' dots: a white 1-pixel outline as wide as the dots' row (x
  211-235, `BAT_X`, against the screen's right edge) and 9 px high (the BPM digits' height, y 21-29). (First drawn
  under the BPM, as wide as "120"; the owner asked for it under the dots, as wide as their row.) The fill is green, 2
  px inside, `bat_fill`: 501 counts empty to 621 full (an estimate: the counts are not yet measured against the
  cell's volts), rounded; red under 531 (plat_battery's no bars) until 535. Charging (2): the fill steps from the
  level to full twice a second. Not read yet (0): the outline alone. GLO2/GLO3's CPU meter moves left of it.
- `app_frame` looks at the gauge four times a second and redraws the header only when its fill or colour changes.
- The host harness: `battery RAW [CHARGING]` sets the reading (620 and 0 by default); expect `batfill`, `batlow`.
- **Memory**: a byte and a few words of RAM; no pool.
- **Tests**: `40_battery` (full, half, low and its hysteresis, not read, charging, GLO3's meter beside it).

## Appendix T.3: copying sequences (2026-12-11)

The owner: "make the sequence library page have the following controls k1 source, k2 destination, k3 until, k4
copy. Source has choice of P1-P32 + S1-S16, so has destination, if k2 is P1-S15 then k3 can be from whatever K2+1
is up to S16. So that multiple copies of the same sequence can be made. remove the long press seq to save and
reserve that for song mode on or off. K4 says COPY and should be turned clockwise to copy, 1st turn says are you
sure, 2nd turn says copied and makes the copy. turning ccw aborts copy." Then: "make it the same layout as the seq
settings page with the sequence displayed and the 4 controls at the bottom, this is the copy to library page".

Built (P7t3):

- **The page** (`PG_SEQLIB`, still page 10 of 42) is **SEQ COPY TO LIBRARY**: its view is `V_SEQ` and its main
  area is SEQ SETTINGS' (the slot's sequence as it plays, dimmed; DRUMS: the 8-track grid). Its own preview of a
  place (`sl_view`, 119 B) is gone: a stored window's steps would need a table job of their own.
- **K1 SOURCE**, **K2 DEST** (P01..P32, S01..S16: `fu.sl_place`, `fu.sl_dst`), **K3 UNTIL** (`fu.sl_until`, DEST ..
  S16; DEST itself shows `--`: that place alone; K2 pushes it along), **K4 COPY** (shows COPY, then SURE?).
- **K4**: a clockwise turn asks (`fu.sl_arm`, the header: `SURE? TURN AGAIN` and the places), a second clockwise
  turn within `SL_ARM_MS` (5 s) copies (`sl_copy`); anticlockwise, or any other knob, cancels. A message a turn
  gives now stays in the header (the knob's value used to replace it).
- **`sl_copy`**: the source read into a local record; each preset bank in the range read, its presets' sequences
  replaced (`sq_to_pre`: steps, window, values, then `pre_seal` for the CRC), and written once; the library object
  likewise; the source itself skipped. A place the slot plays (its own preset's, or the S place in `sq_cur`) is put
  into the slot too (`sq_to_slot`), so a later SAVE doesn't write the old sequence back. Refused while a backup
  holds the buffer. At most 8 banks and the library object are rewritten (each erase can click the sound).
- **SAVE** on the page stores the slot's sequence into DEST (S places only); the long SEQ load and its undo are
  gone, and a **long SEQ** turns the song on or off as on SEQ SONG.
- **Memory**: about 119 B of RAM back (the preview), 3 bytes and a word of state more.
- **Tests**: `39_seqlib` rewritten (SAVE into S01, S01 copied to S02-S04 after the question, cancelling, another knob
  forgetting the question, UNTIL clamped, a copy into P01, a copy into the place in use playing at once, the long
  SEQ song toggle, the drums' own places).

### T.3, then: OWN, the song's total, the factory presets' sequences (2026-12-11)

The owner: "copy page works, when it opens the source should be set to the current preset and say this or own to
signify that it source is current preset. on the song page, display the total bars of the song to the left of the
battery indicator like "total - 16 bars" for however many bars in total". Then: "randomize all the sequences for
the initial presets, so that they are not all the same on 1st boot".

- **SOURCE opens on OWN**: `go_page` to `PG_SEQLIB` (and ALGO while on it) sets `fu.sl_place` to the slot's preset's
  place; K1 and the copy's messages show it as `OWN` (`sq_canon`).
- **TOTAL - n BARS** (`song_bars`: the entries' bars before the first END, RESTs included) in the header's second
  row on SEQ SONG, left of the battery, always (also while a turned value or a message shows on the left).
- **The factory presets' sequences**: `pre_random_seq` (presets.c) draws a preset's SEQ window, STEPS (4, 8, 16 or
  32), RATE, RANGE, DENSITY and GATE; SOURCE is the window, KEYS and SEQ on/off are kept. `fac_named` calls it
  before its recipe (a recipe's SEQ keys win), from `fac_seed` (each FM-1 and each remake its own; the harness:
  fixed). The drums keep their kits' patterns. The owner chose "Remake on next update": **`FAC_GEN` 4**, so the
  first start after this update remakes every bank once (saved presets too, as Appendix R's did); the songs, the
  library's S places and the settings are kept. 5_foundations and 8_presets expect `banks_made` 4.
- **Tests**: 39_seqlib (SOURCE opens on P17; P01 and P02's drawn steps), 38_song (`songtotal_0`).

## Appendix V: DRUMS' SEQ DRUM page, K1-K4 (2026-12-11)

The owner: "on the drum sequence second page make k1 select function, k2 zoom, k3 x, and k4 is y. selection of drum
track is only by black keys. allow zoom to zoom out further so there a few wavecycles of the function".

Built (P7v):

- **The page**: `{P_DFUNC0, C_DK3, C_DK4, C_DK5}`; the track is the black keys' alone (TRACK off the page). `page_ctl`:
  RECORD K3 ROTATE; EUCLID K2 HITS, K3 ROTATE; a fractal or shape K2 ZOOM, K3 X, K4 **Y**.
- **Y** has no registry ID of its own (the registry is full): a fractal track's **ROTATE** value is its Y (`ctl_name`
  shows `Y`; ROTATE's range is now -32..31). `drum_at` doesn't rotate a fractal track, `drum_frac` adds Y/32 of the
  window's height to the view's y (2-D: the line through the plane moved up to half the window's width); up moves
  the curve down against DENSITY (fewer hits). No factory kit has a fractal track with a rotation (their GROOVE
  tracks have none), so no stored kit changes; a FUNCTION turn across fractal / not fractal sets the value to 0, and
  `drum_take` (a step edited on a fractal track) does too. On the REC page K4 is Y for a fractal track.
- **ZOOM out**: ZOOM's range is -48..100 (16 a doubling): `drum_frac` lets a 1-D function's window out to
  `FR_ZOOM_LO` (8 cycles: `dr_ctx.width` set after `fr_prep`, which stops a fractal at one period; `fr_raw` already
  takes the phase within a cycle); X moves one period at most. MANDEL, JULIA and SHIP stop at 0, and so does EUCLID's
  HITS (`drum_lim`, also as a FUNCTION turn lands). The cache key (`dr_key`) holds ZOOM + 48 and Y + 32.
- **Memory**: a few dozen bytes of code; no RAM, pool or store.
- **Tests**: `41_drumseq` new (each FUNCTION's knobs, `kctl_K`; HITS and ROTATE from 0; ZOOM to -48; Y +31 fewer
  hits, -32 every step; MANDEL from 0; back to RECORD, Y gone); 18_drums picks TOM with its black key, K1 FUNCTION,
  K2 HITS. web/editor/fractal_data.js, the bundle and docs/PARAMS.md made again; docs/img/drums_seq_drum.png taken
  again.

## Appendix W: measuring the audio load (2026-12-11)

The owner: XRUNS still happen now and then, and with all four slots on preset 1 playing their sequences the load goes
past 100 %. A review (not in this file: the plan file of that session) listed likely causes: the flash cache's misses
(only six render functions run from RAM; the main loop's work pushes the rest out of the cache), note-on bursts
(`str_pluck` and `str_tune` in the interrupt), `str_tune` every chunk, the per-sample oscillator path (PM, FEED,
WARP, NOISE, the top mip levels), and table fades. The owner asked to measure first.

Built (P7w):

- **The render's counts** (`syn_blk_t syn_blk`, synth.h): zeroed as `synth_render` starts; note-ons and drum hits,
  voices at the end, and chunks of table oscillators (`tab_chunk`), fading ones, slow ones (the per-sample path),
  STRING, CHAOS, drum tracks, `slot_out` and the reverb. A few increments a chunk.
- **The main loop's stage** (`ml_at`, app.c): set by `frame_run` (the old `app_frame`) as it goes: SAVER (intro,
  screensaver), INPUT, MATRIX (`mod_frame`), TABLES (`jobs_run`), SYSEX (`frx_frame`, PERF), STORE (settings saved,
  a preset read), DRAW, OTHER; IDLE outside the app's frame (the platform's work: USB, display transfers, SysEx in).
- **The worst block** (`worst_t`): `app_render` notes each block's load with the counts, the stage and the page into
  three records: 1 s (`worst_sec`, PERF), 10 s (`worst_cur`/`worst_last`, GLO3) and since the start (`worst_ever`,
  the debug stats). Hot blocks (over 80 %) are counted by stage.
- **GLO3**: XRUNS and SHED top right; under the meter three FONT_T lines: WORST n% IN stage ON page (EVER n%);
  VOICES, NOTES, SLOTS, DRUMS, REVERB; TABLE, FADE, SLOW, STRING, CHAOS (oscillators: chunks / 8); OVER 80%: the
  three stages with the most hot blocks. The SLOT COLOURS label went (the footer names the knobs).
- **SysEx PERF** (protocol 1, no change to the others): the computer sends PERF_GET `14 mode` (0 stop, 1 one report,
  2 one a second; 2 and 0 are acknowledged); the FM-1 sends PERF `24`: version 1, ML_N, uptime (s, 3 bytes),
  average and peak (%), XRUNS, SHED (14 bits each, saturating), then two records (the last second's worst, the worst
  since the start): load (%, 14 bits), stage, page, voices, note-ons, then 14-bit chunk counts of TABLE, FADE, SLOW,
  STRING, CHAOS, drums, slots and reverb, then ML_N hot counts. Sent from the main loop once a second while asked
  (never during a bulk; stopped when the USB session changes or a send fails).
- **The web editor**: a **Performance** tab (start, stop, clear, a graph of average, peak and worst, the last 200
  lines, **Save log .csv**, one line a second); the editor asks again if reports stop for 3 s. `fractal_data.js` has
  the pages' titles (`pages`), from the harness.
- **fm1-base's debug stats** (`debug_stats = true`, `plat_stats_enable(1)` in `app_init`): the longest render, the
  longest interrupts-off and main-loop pass, in flash every 5 minutes, waiting for a quiet moment (`app_stats_quiet`:
  no sequence, ARP or voice); the app's 7 bytes `worst% stage voices slow fade hot` (since the start). Read with
  `base/tools/fm1_remote.py stats`.
- **Memory**: about 330 B of RAM (four `worst_t` records, the debug stats' queue ~300 B in .noinit), a little code.
- **Tests**: `42_perf` new (all four slots playing; the counts; GLO3; PERF once, each second, off). 21_extras'
  glo3_speaker taken again; docs/img/glo3_load.png new (README), glo3_colours.png gone (no test made it).

**The owner's first log** (all four slots on preset 1, all sequences playing, GLO3 open): average 82-86 %, peak
99-106 % every second, about 2 XRUNS and 16 SHEDs a second. The worst blocks held no note-ons, no STRING or CHAOS:
8 voices, about 14-18 TABLE, 0-5 FADE and 2 SLOW oscillators, 5 drum tracks, 4 slots' effects, the reverb. About 140
of the 172 blocks a second were over 80 %, so OVER 80% by stage only showed where the main loop spends its time
(DRAW about half, TABLES a fifth). The load is steady, not spikes.

**W.2 (P7w2)**, waiting for the owner's report:

- **The profile**: `syn_prof[SYN_PR_N]`, plat_ticks24's ticks of each part of `synth_render` (START: events, shed,
  `slot_block`; CONTROL: `slot_chunk`, the clock; VOICES; DRUMS; FX1-FX4: each slot's `slot_out` and its fades;
  REVERB; OUTPUT), about 64 timer reads a block; app_render adds APP (the rest: MIDI in, the scope's tap). Each
  second: every part's average and most (`prof_last`), and every main-loop stage's blocks and average load.
- **GLO3**: line 4 BY STAGE (the three stages with the most blocks, their average load), line 5 TIME (VOICES, DRUMS,
  FX, REV, CTRL, REST); the colours 8 px lower.
- **PERF version 2**: after version 1's body, PR_N, each part's average and most (0.1 %), then each stage's blocks
  and average load (0.1 %). The editor shows them and adds them to the CSV (`t_PART_avg/max`, `st_STAGE_blocks/avg`).
- **Shedding**: `app_overload` sheds only when the smoothed load is over 95 % or 8 blocks in a row were over 90 %,
  at most once each 8 blocks (it shed on every block over 90 % before: 16 a second in the owner's log).
- **`audio_ahead = true`**: a block rendered a block ahead, so a late one plays whole while the next catches up
  (5.8 ms more latency, 2 KB of RAM). The CPU clock stays at 360 MHz (the owner).
- **Tests**: 42_perf checks the profile (`prof_parts`, `stage_blocks`).

## Appendix X: v3, a clean break (2026-12-11)

The owner's request: *an FX page like the matrix, a list the audio passes through in order, only the listed effects
active (K1 the place, K2 the effect, K3 dry/wet, K4 on/off), the effect pages dimmed when not included; three
oscillators instead of four; no old formats or presets kept ("nobody else has used this yet"), with a clear note that
earlier versions won't work; split the code if it helps; macro knobs MOD1–MOD4 in the matrix; mute and solo on the slot
levels (fast clockwise solos, fast anticlockwise mutes, slower turns the level), also on HOME2 K4; scale LEDs under KEY
LOCK, out-of-key notes muted; a view of all four slots' songs.* Built on branch `v3` (from `debug/audio-load`, so the
load meter stays to measure the difference).

**X.1 The clean break.** `PRE_MAGIC` "FRP3" version 1, `BANK_MAGIC` "FRB5", `SET_MAGIC` "FRC3", backup format 4
(`APP_BACKUP_VERSION_MIN` 4), `FAC_GEN` 1, `APP_VERSION_STR` "3.0". Everything that read an older layout is gone
(`pre_v5`..`pre_v11`, `pre_from_frb3`, `pre_from_v4`, the v1 settings, `w5_get`/`w5_put`, `lrate_from_old`, the web
editor's `upgrade`). A store from v2 is ignored: the first start makes a new factory set and settings. Registry IDs
were **renamed in place, never renumbered** (`P_FENV` is `P_E3A`, `P_W4_0` is `P_WL3_0`, ...): 322–324 are spare.
LFO3's window now lives in the preset's `view[]` (`PRE_NVIEW` 8) like the others.

**X.2 Three oscillators.** `NOSC` = `SYN_OSC` = 3; OSC4's IDs became MOD1–MOD4 (`P_MOD1`, 304) and LFO3's window
(`P_WL3_0`, 289); EDIT7/EDIT8 are gone; the nine factory recipes that used OSC4 were rewritten for three; the random
draw gives 1–3 oscillators. The string lines (`fz_str`) are 12 KB instead of 16. CC 102–113 are OSC1–3's windows.

**X.3 FX CHAIN** (`PG_FXCH`, the FX button's first page). `P_FX1`..`P_FX4` (312–315) hold an effect each (`FX_NONE`,
`FX_DIST`, `FX_COMP`, `FX_CHORUS`, `FX_DELAY`; one place at most each); `P_XON` (316) and `P_KON` (321) are DIST's
and COMP's ON beside the old `P_CHO_ON` and `P_DLY_ON`. `slot_apply` builds `fx_order[4]`: an effect is there only if
it is listed and ON. `slot_out` runs the filter and DRIVE, then the four places in order, then LEVEL/PAN and the
reverb send; a delay taken out keeps running unheard for two line lengths so its tail dies away. The FX2–FX5 pages
say `OFF: NOT IN THE FX CHAIN` and grey their values (`fx_page_idle`); a long FX on FX CHAIN, FX4 or FX5 turns that
effect on or off. Factory, random and screensaver sounds set DIST/COMP ON when their AMOUNT is above 0 (`pre_fx_on`).
CPU: the effects already skipped their work when off, so the chain saves CPU only by having fewer effects on; what
it adds is the order and a clear view of what runs.

**X.4 MACROS** (`PG_MACRO`, HOME4): MOD1–MOD4 0–100 %, preset values, matrix sources `MS_MOD1`..`MS_MOD4` (in the
places the old LFO4 and ENV4 sources had, and two new), in SOURCE's order after WHEEL; CC 114–117.

**X.5 MUTE and SOLO.** `mute_mask`, `solo_mask` (slots.c; not stored). `lev_turn` on GLO2's four LEVELs and HOME2's
K4 (`C_MVOL`, the edited slot's): a movement starts after 150 ms still; four detents one way, each < 30 ms after the
last (the movement's first counts), SOLO (clockwise) or MUTE (anticlockwise), toggling, the level put back to the
movement's start; the knob then rests 300 ms. A muted slot, or any slot not soloed while one is, gets level 0 in
`slot_apply`. GLO2's meters show M and S; the footer says MUTED, SOLO or (SOLO).

**X.6 SEQ ALL SONGS** (`PG_SONGS`): four columns, each entry's preset and bars, the playing entry marked; K1
(`C_SGTOP`) scrolls.

**X.7 KEY LOCK's keys.** With KEY LOCK on, keys whose note is in the key glow (`plat_lights`' dim keys) and the others
play nothing (`KEY_MUTED`); MIDI in and SysEx notes are still moved into the key.

**X.8 The split.** `app.c` includes its parts in order (CLAUDE.md's Layout); the concatenated parts were checked
byte-for-byte against the old `app.c` before any v3 change. The split changes no code generation.

**X.9 Pages**: 43 (HOME4 MACROS, SEQ ALL SONGS and FX CHAIN added; EDIT7 and EDIT8 gone).

**To try on the FM-1**: the first start makes new presets (expected); CPU and XRUNS with all four slots against
W.2's log; FX CHAIN order (DELAY before DIST against after); MUTE/SOLO flicks on HOME2 and GLO2 (is four quick
detents right?); a MOD1 row moved from HOME4; KEY LOCK's lit keys; SEQ ALL SONGS with songs playing.

## Appendix Y: v3.1, any effect in any place (2026-12-11)

The owner's request: *the FX chain able to choose any effect in any of the 4 places; the following 4 pages only the
effects selected into the chain, labelled FX1 to FX4; an effect already in the chain cannot be added again except for
the filter.* Asked about the filter: *only one filter, kept as per note filter*. About the reverb: *a simpler shorter
reverb, one per slot if there is space, else one reverb that can be put on any one slot only*.

**Y.1 The effects.** `FX_FILTER` and `FX_REVERB` were added at the end of the `FX_*` enum (presets store the places'
effects by number). K2's order is `--`, FILTER, DIST, COMP, CHORUS, DELAY, REVERB (`FX_ORD`). FILTER is the voices'
own filter (per note), so it is offered in place 1 only and always runs first; it is in the chain and ON
(`P_FLT_ON`) or the voices are unfiltered. Its DRY/WET shows `--`. Each other effect can be in one place at most.

**Y.2 The pages.** FX CHAIN, then FX1–FX4 (`PG_FX1`..`PG_FX4`): each place's page is the page of its effect (`FXPG`,
through `pgp`), titled by the place; an empty place's page is passed over by FX and SELECT (`pg_ok`). FX5 and FX6
are gone: 41 pages. A long FX on a place page turns its effect on or off; elsewhere (not FX CHAIN) every effect in the
chain goes on or off together. The registry's page names are the effects' (FILTER, DELAY, CHORUS, DIST, COMP,
REVERB), so the matrix's destination groups say what they are.

**Y.3 REVERB per slot.** The shared send reverb (`syn_rev`, `rv_in`, `rev_run`) is gone. Each slot has its own in its
chain (`rev_pass`, inline in `slot_out`): the same Freeverb network at 22.05 kHz with half the line lengths (combs
401, 389, 373, 353; allpasses 139 + 83 and 109 + 53; 1,900 16-bit floats a slot, `SYN_RV_SLOT`), 15.2 KB of pool for
the four (the shared one was 7.6 KB). It takes the slot's (L + R) / 2 and mixes its stereo out by MIX:
dry × (1 − MIX / 2) + wet × MIX. SIZE (T60) and TONE are the preset's now (they were global), MIX is `P_RVSEND`
(was SEND: the matrix and CC 91 move it), ON is `P_RVON` (322, the first spare ID). Out of the chain, or off, its tail
dies away unheard until it is quiet (`rv_quiet`), and a slot with nothing playing runs no reverb. Put in with MIX at
0, MIX comes in at 25 %. The screensaver's sounds get MIX 40–70 % and SIZE 4.5 s; random draws vary SIZE and TONE.

**Y.4 v3.0 presets.** `PRE_VERSION` 2; `pre_upgrade` converts a version-1 preset when a bank loads and when a SysEx
preset comes in: FILTER first if it was on, then the effects that were on, REVERB if its SEND was above 0, then those
that were off, while there is room; SIZE and TONE get their defaults. The factory set is not remade (`FAC_GEN` stays),
so the owner's saved v3.0 presets keep their sound. The web editor reads version 2 only. Drawn sounds build their chain
from the effects they use (`pre_fx_on`: FILTER, DIST, COMP, CHORUS, DELAY, REVERB; past four, COMP then CHORUS then
DIST left out). `APP_VERSION_STR` "3.1".

**To try on the FM-1**: K2 on each place (FILTER only in place 1; effects in other places passed over); FX and SELECT
passing an empty place; a REVERB on two slots at once, SIZE and TONE by ear; a v3.0 preset that had the delay and
a reverb send (they should come back in its chain); CPU with four reverbs on against v3.0's log.

