/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope's stem renderer: the real app and DSP (through the host harness's simulated FM-1, sim.c), driven by a
 * script of timed notes, writing the sound as raw float32 (interleaved stereo, 44.1 kHz). Made for soundtrack tools
 * (FractalSoundtrack) that compose a stem as a script and render it offline, as a22-soundtrack's a22_stem does for
 * A22; its commands are a22_stem's, plus FractalScope's own.
 *
 *   stem OUT.f32 SCRIPT.txt
 *
 * Script lines (one each; # a comment):
 *   slot S            the slot the notes play (1-3 FRACTAL, 4 DRUMS; default 1); it becomes the edited slot
 *   preset N          that slot's preset N (1-32): slots 1-3 the named factory sounds, slot 4 the kits
 *   sound NAME        a named factory sound by its name (any of slots 1-3's 96: e.g. sound GRAND PIANO); its slot
 *                     becomes the stem's
 *   inst N / algo N   a22_stem's names: slot N + 1 / preset N + 1
 *   tempo BPM         GLO1 TEMPO (30-300): the ARP, the SEQ, synced LFOs and delays
 *   param KEY V       a registry value (docs/PARAMS.md) of the slot, or a global one; KEY: its ID, its NAME (the
 *                     first of that name: names repeat) or PAGE:NAME (REVERB:MIX, DELAY:MIX). Names with a space: _
 *                     for it (KEY_LOCK)
 *   cc N V            a MIDI CC on the slot's channel (FractalScope's CC map: docs/MANUAL.md)
 *   octave N          the notes moved N octaves (-3..3)
 *   gain G            the output multiplied by G
 *   midi_on N V / midi_off N   a note on and off on the slot's channel (slot 4: General MIDI drums)
 *   in_tune           the slot's sound held in tune, for a score that must agree with a video's other sounds: every
 *                     matrix row whose destination is a pitch (the voice's PITCH, an oscillator's PITCH or DETUNE,
 *                     GLIDE) at depth 0, and GLIDE 0. Its oscillators' own detunes stay (a constant, not a drift), and
 *                     its timbre, filter and level still move. After the sound is loaded (a new sound needs it again)
 *   press NAME        a button pressed for one frame (PLAY starts the preset's own sequence, as on the FM-1)
 *   wait_samples N    N frames of sound rendered (written while recording)
 *   rec_start / rec_stop   the output written from here / not
 *   knob K V, knob_quiet K V, fx ...   a22_stem's: accepted and ignored (FractalScope's sounds are its presets)
 *
 * Timing: the app reads MIDI at the start of each render call, and the synth works in chunks of SYN_CHUNK (32 frames,
 * 0.73 ms), so the renderer renders 32 frames at a time and a note sounds at the first chunk at or after its time.
 * rec_start waits for a chunk's start, so a note a multiple of 32 frames after it sounds on its frame exactly.
 * The main loop (app_frame: the fractal tables' jobs, the UI) runs every 735 frames, 60 times a second, as the harness
 * does. A preset loaded while not recording is given up to 3 s (unrecorded) for its tables; while recording it builds
 * them as it plays, as the FM-1 does. The render is deterministic: the same script gives the same bytes. The factory
 * set is the FM-1's (APP_STEM: not the harness's, whose preset 17 is INIT), drawn with the harness's fixed seed. */
#define APP_STEM                         /* the factory set as the FM-1 makes it (no harness test fixtures: banks.c) */
#define main sim_main
#include "sim.c"
#undef main

static FILE *st_out;
static int st_rec, st_oct, st_slot;
static float st_gain = 1.0f;
static uint64_t st_target, st_next_frame = 735u;   /* frames asked for; the next main-loop pass */
static int32_t st_chunk[2 * SYN_CHUNK];
static uint32_t st_have, st_used;        /* frames of st_chunk rendered, and of those passed on */

static void st_write(const int32_t *lr, uint32_t n)
{
    uint32_t i;
    float f[2 * SYN_CHUNK];
    if (!st_rec)
        return;
    for (i = 0; i < 2u * n; i++)
        f[i] = (float)lr[i] * (1.0f / 8388608.0f) * st_gain;
    fwrite(f, sizeof(float) * 2u, n, st_out);
}

static void st_render_to(uint64_t t)     /* sound up to frame t: whole chunks rendered, the frames up to t passed on */
{
    while (sim_samples - (st_have - st_used) < t) {
        uint32_t want = (uint32_t)(t - (sim_samples - (st_have - st_used)));
        if (st_used == st_have) {        /* a new chunk */
            app_render(st_chunk, SYN_CHUNK, 3000u * 3000u >> 12);   /* MASTER at about 3/4, as the harness */
            st_have = SYN_CHUNK;
            st_used = 0;
            sim_samples += SYN_CHUNK;
            if (sim_samples >= st_next_frame) {
                st_next_frame += 735u;
                ms_calls = 0;
                app_frame();
            }
        }
        if (want > st_have - st_used)
            want = st_have - st_used;
        st_write(st_chunk + 2u * st_used, want);
        st_used += want;
    }
}

static void st_wait(uint32_t n)
{
    st_target += n;
    st_render_to(st_target);
}

static void st_settle(void)              /* a new sound's tables made before the recording starts (at most 3 s) */
{
    int k;
    if (st_rec)
        return;
    for (k = 0; k < 180 && jobs_pending(); k++)
        st_wait(735u);
    st_wait(2205u);                      /* (and 50 ms for the swap and the old sound's fade) */
}

static uint32_t st_channel(void) { return mch_out(st_slot); }

static void st_midi(uint32_t st, uint32_t d1, uint32_t d2)
{
    if (midi_qn >= 60u)                  /* (the harness's queue full: into the synth's events now, as the next chunk's
                                            render call would) */
        midi_in();
    midi_qt[midi_qn % 64] = plat_ticks24();
    midi_q[midi_qn++ % 64] = (st >> 4 & 0xFu) | (st | st_channel()) << 8 | (d1 & 0x7Fu) << 16 | (d2 & 0x7Fu) << 24;
}

static void st_slot_set(int s)
{
    st_slot = s < 0 ? 0 : s >= NSLOTS ? NSLOTS - 1 : s;
    slot_edit(st_slot);
}

static void st_preset(int n)
{
    n = n < 1 ? 1 : n > NPRESETS ? NPRESETS : n;
    slot_from_preset(st_slot, n);
    slot_loaded(st_slot);
    st_settle();
}

static int st_sound(const char *name)    /* a named sound of slots 1-3: 1 found */
{
    int g, n;
    for (g = 0; g < NSLOTS - 1; g++)
        for (n = 1; n <= NPRESETS; n++) {
            bank_read(g, (n - 1) / PRE_PER_BANK);
            if (!strncmp(BK->p[(n - 1) % PRE_PER_BANK].name, name, PRE_NAME) && strlen(name) <= PRE_NAME) {
                st_slot_set(g);
                st_preset(n);
                return 1;
            }
        }
    return 0;
}

static int st_pitch_dst(int id)          /* a matrix destination that moves the pitch */
{
    int k;
    if (id == P_PITCH || id == P_GLIDE)
        return 1;
    for (k = 0; k < NOSC; k++)
        if (id == P_OPIT[k] || id == P_ODET[k])
            return 1;
    return 0;
}

static int st_in_tune(void)              /* the slot's pitch rows at depth 0 and GLIDE 0: the rows changed */
{
    slot_t *sl = &slot[st_slot];
    int k, n = 0;
    for (k = 0; k < PRE_ROWS; k++)
        if (sl->mtx[k].depth && st_pitch_dst(sl->mtx[k].dst_lo | sl->mtx[k].dst_hi << 8)) {
            sl->mtx[k].depth = 0;
            n++;
        }
    pset(sl, P_GLIDE, 0);
    param_changed_s(st_slot, P_GLIDE);   /* (slot_apply: the rows and GLIDE into the engine) */
    return n;
}

static int st_param_id(const char *s)    /* an ID, a NAME (the first of that name), or PAGE:NAME (REVERB:MIX) */
{
    int id;
    const char *c = strchr(s, ':');
    if (s[0] >= '0' && s[0] <= '9')
        return atoi(s) < NPARAM ? atoi(s) : -1;
    for (id = 0; id < NPARAM; id++) {
        if (!REG[id].name)
            continue;
        if (c ? REG[id].page && !strncmp(REG[id].page, s, (size_t)(c - s)) && !REG[id].page[c - s] &&
                    !strcmp(REG[id].name, c + 1)
              : !strcmp(REG[id].name, s))
            return id;
    }
    return -1;
}

int main(int argc, char **argv)
{
    FILE *sf;
    char line[512];
    int ln = 0, bad = 0;
    if (argc < 3) {
        fprintf(stderr, "usage: stem OUT.f32 SCRIPT.txt\n");
        return 2;
    }
    sf = fopen(argv[2], "r");
    if (!sf) {
        perror(argv[2]);
        return 1;
    }
    st_out = fopen(argv[1], "wb");
    if (!st_out) {
        perror(argv[1]);
        fclose(sf);
        return 1;
    }
    for (ln = 0; ln < SIM_OBJS; ln++)
        store_len[ln] = -1;
    ln = 0;
    outdir = ".";
    app_init();
    app_ui_init();
    st_wait(735u * 30u);                 /* the first start: the factory banks made, the first sounds' tables */
    st_slot_set(0);
    while (fgets(line, sizeof line, sf)) {
        char cmd[32] = "", rest[256] = "";
        char *p = line, *e;
        int a = 0, b = 0;
        float g;
        ln++;
        while (*p == ' ' || *p == '\t')
            p++;
        for (e = p + strlen(p); e > p && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' '); e--)
            e[-1] = 0;
        if (!*p || *p == '#' || sscanf(p, "%31s", cmd) != 1)
            continue;
        if (strlen(p) > strlen(cmd))
            snprintf(rest, sizeof rest, "%s", p + strlen(cmd) + 1);
        sscanf(rest, "%d %d", &a, &b);
        if (!strcmp(cmd, "slot"))
            st_slot_set(a - 1);
        else if (!strcmp(cmd, "inst"))
            st_slot_set(a);
        else if (!strcmp(cmd, "preset"))
            st_preset(a);
        else if (!strcmp(cmd, "algo"))
            st_preset(a + 1);
        else if (!strcmp(cmd, "sound")) {
            if (!st_sound(rest)) {
                fprintf(stderr, "stem: line %d: no sound named '%s'\n", ln, rest);
                bad = 1;
            }
        } else if (!strcmp(cmd, "tempo")) {
            glob[P_TEMPO] = (int16_t)(a < 30 ? 30 : a > 300 ? 300 : a);
            param_changed_s(st_slot, P_TEMPO);
        } else if (!strcmp(cmd, "param")) {
            char k[64] = "";
            int id, v = 0;
            sscanf(rest, "%63s %d", k, &v);
            for (e = k; *e; e++)
                *e = *e == '_' ? ' ' : *e;
            id = st_param_id(k);
            if (id < 0) {
                fprintf(stderr, "stem: line %d: no value '%s'\n", ln, k);
                bad = 1;
            } else {
                v = v < REG[id].lo ? REG[id].lo : v > REG[id].hi ? REG[id].hi : v;
                pset(&slot[st_slot], id, v);
                param_changed_s(st_slot, id);
            }
        } else if (!strcmp(cmd, "in_tune"))
            st_in_tune();
        else if (!strcmp(cmd, "cc"))
            st_midi(0xB0u, (uint32_t)a, (uint32_t)b);
        else if (!strcmp(cmd, "octave"))
            st_oct = a < -3 ? -3 : a > 3 ? 3 : a;
        else if (!strcmp(cmd, "gain")) {
            if (sscanf(rest, "%f", &g) == 1)
                st_gain = g;
        } else if (!strcmp(cmd, "midi_on")) {
            int n = st_slot == NSLOTS - 1 ? a : a + 12 * st_oct;   /* (drums: the note names the drum) */
            if (n >= 0 && n < 128)
                st_midi(0x90u, (uint32_t)n, (uint32_t)(b < 1 ? 1 : b > 127 ? 127 : b));
        } else if (!strcmp(cmd, "midi_off")) {
            int n = st_slot == NSLOTS - 1 ? a : a + 12 * st_oct;
            if (n >= 0 && n < 128)
                st_midi(0x80u, (uint32_t)n, 0u);
        } else if (!strcmp(cmd, "press")) {
            int i = lookup(BTN, NB, rest);
            if (i < 0) {
                fprintf(stderr, "stem: line %d: no button '%s'\n", ln, rest);
                bad = 1;
            } else {
                sim_btn |= 1u << i;
                st_wait(735u);
                sim_btn &= ~(1u << i);
                st_wait(735u);
            }
        } else if (!strcmp(cmd, "wait_samples")) {
            if (a > 0)
                st_wait((uint32_t)a);
        } else if (!strcmp(cmd, "rec_start"))
            st_rec = 1;
        else if (!strcmp(cmd, "rec_stop"))
            st_rec = 0;
        else if (!strcmp(cmd, "knob") || !strcmp(cmd, "knob_quiet") || !strcmp(cmd, "fx") ||
                 !strcmp(cmd, "master_eq"))
            ;                            /* (a22_stem's, for A22's own controls) */
        else {
            fprintf(stderr, "stem: line %d: unknown command '%s'\n", ln, cmd);
            fclose(sf);
            fclose(st_out);
            return 2;
        }
    }
    fclose(sf);
    fclose(st_out);
    return bad;
}
