/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: the settings (object 0): the global values, each slot's preset and colour, kept sketches, songs.
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* ================================================================ settings */
/* "FRC3" (object 0): what the instrument keeps apart from its presets: the global values, each slot's preset and
 * colour, the edited slot, whether the factory banks were made, the kept drawings, GLO6 SCOPE and the songs. v3 reads
 * no older settings (v2's FRC2, v1's FRC1: defaults instead) */
#define SET_MAGIC 0x33435246u            /* "FRC3" */
/* ETCHSKETCH kept (Appendix J): a window's drawing as it was when its FUNCTION turned to another, brought back when it
 * turns to ETCHSKETCH again; per slot and window, in the settings (so it outlasts a power cut, not a preset) */
typedef struct {
    uint8_t has, pen, smooth, rsv;       /* has: a drawing kept; the pen's column; SMOOTH (fr_view_t detail, rsv) */
    uint8_t pts[16];                     /* the drawing: fr_view_t's first 16 bytes */
} sk_keep_t;
static sk_keep_t sk_keep[NSLOTS][NVIEW];
/* (Appendix T) SONG: each slot's chain of presets, each played for a number of bars (4 beats each), kept in the
 * settings. An entry's pre: SONG_END (the song ends there and plays again from entry 1), SONG_REST (its bars
 * silent: the preset stays, its sequence steps silently) or SONG_PRE + the preset - 1 */
#define SONG_N 32                        /* entries a song */
#define SONG_BARS 64                     /* an entry's most bars */
enum { SONG_END, SONG_REST, SONG_PRE };
typedef struct { uint8_t pre, bars; } song_ent_t;
static song_ent_t song[NSLOTS][SONG_N];
static uint8_t song_on[NSLOTS];          /* the slot's sequence follows its song (a long SEQ on SEQ SONG) */
#define SONG_SAME (SONG_PRE + NPRESETS)  /* (Appendix T.2) an entry's pre: the sound already loaded, kept */
/* (Appendix T.2) a sequence apart from its sound: the recorded steps, the SEQ window and the sequence's values
 * (sq_ids: the engine's). A song entry's sequence (song_seq) and the slot's own now (sq_cur): SQ_OWN (its preset's),
 * SQ_P0 + n - 1 (preset n's) or SQ_S0 + n - 1 (the library's place n, kept in OBJ_SEQ0/OBJ_SEQ0 + 1) */
#define SQ_N 16                          /* the library's places a slot */
enum { SQ_OWN = 0, SQ_P0 = 1, SQ_S0 = SQ_P0 + NPRESETS, SQ_END = SQ_S0 + SQ_N };
#define SQ_NV 35                         /* values a sequence keeps (DRUMS': 35; FRACTAL's: 7) */
typedef struct {                         /* a sequence as kept: 119 bytes (an empty library place: v[0], STEPS, 0) */
    pre_step_t rec[PRE_STEPS];
    uint8_t view[PRE_VIEW_B];            /* the SEQ window (fr_view_t) */
    uint8_t v[SQ_NV];                    /* sq_ids' values (each 0..127) */
} sq_rec_t;
_Static_assert(sizeof(sq_rec_t) == 119, "a sequence: 119 bytes");
typedef struct {                         /* a library object: two slots' 16 places (3,816 of 3,840 bytes) */
    uint32_t magic;
    uint16_t size, count;                /* bytes stored; places (2 x SQ_N) */
    sq_rec_t r[2][SQ_N];
} sq_bank_t;
#define SQ_MAGIC 0x31515246u             /* "FRQ1" */
static uint8_t song_seq[NSLOTS][SONG_N]; /* each entry's sequence (SQ_*) */
static uint8_t sq_cur[NSLOTS];           /* the sequence each slot's working copy has (SQ_*: SQ_OWN after a preset
                                            loads; edits don't change it) */
static struct {                          /* a song as it plays (main loop) */
    int32_t next;                        /* the bar, from the sequence's start, at which the next entry begins */
    uint32_t gen;                        /* the render's song_gen as last seen */
    uint8_t ent;                         /* the entry playing (or about to: its preset loaded, EV_SEQ_AT sent) */
    uint8_t run;                         /* following the sequence (0: find the entry from where it is) */
    uint8_t rest;                        /* a REST entry: the sequence silent (slot_apply's seq_on) */
} sg[NSLOTS];
typedef struct {
    uint32_t magic;
    uint16_t size, nparam;               /* bytes stored; values in g[] (NPARAM) */
    uint8_t preset[4];                   /* each slot's preset, 1..32 */
    uint8_t theme[4];                    /* slots 2..4's colours (slot 1's is THEME, a global value) */
    uint8_t ed_slot, banks_made;         /* banks_made: FAC_GEN when the factory set was made */
    uint8_t rsv[2];
    int16_t g[NPARAM];                   /* the global values by registry ID (the others 0) */
    sk_keep_t sk[NSLOTS][NVIEW];         /* (Appendix J) each slot's last drawing on each window */
    uint8_t col[NSLOTS][2];              /* (Appendix K) each slot's COLOUR1 and COLOUR2 */
    uint8_t scope[4];                    /* (Appendix S) GLO6 SCOPE: CHANNELS, LISSAJOUS, TIME, GAIN */
    uint8_t song_on[4];                  /* (Appendix T) each slot's SONG on, and its song */
    song_ent_t song[NSLOTS][SONG_N];
    uint8_t song_seq[NSLOTS][SONG_N];    /* (Appendix T.2) each entry's sequence */
} fz_settings_t;
#define SET_SIZE ((uint32_t)sizeof(fz_settings_t))
#define SET_WAIT_MS 2000u                /* a global or a slot's preset changed: written this long after */

static uint8_t theme_x[NSLOTS];          /* slots 2..'s colours (section 8.1) */
static uint8_t slot_col[NSLOTS][2];      /* (Appendix K) COL32 indexes: COLOUR1, COLOUR2 (the settings store them) */
/* (Appendix S) GLO6 SCOPE's settings (the settings store them): CHANNELS L+R or L/R (each its own half and colour),
 * LISSAJOUS (L across, R a quarter of the note's period later up), TIME (AUTO: 2 cycles of a held note, else 1 ms a
 * division; cycles; ms a division) and GAIN (AUTO: the recent peak fills it; or fixed) */
enum { SC_CHAN, SC_XY, SC_TIME, SC_GAIN };
static uint8_t sc_set[4];
static const uint8_t SC_N[4] = {2, 2, 6, 5};
static const char *const SC_LIST[4][6] = {{"L+R", "L/R"}, {"OFF", "ON"},
                                          {"AUTO", "1 CYCLE", "4 CYCLES", "0.5 MS", "1 MS", "2 MS"},
                                          {"AUTO", "0 DB", "+6 DB", "+12 DB", "+24 DB"}};
static uint8_t banks_made;               /* the first run wrote the 16 banks */
static uint8_t first_run;                /* no banks: app_ui_init makes them */
static uint8_t bu_held;                  /* a backup streams: no saving (app_backup_hold) */
static uint32_t set_due;                 /* plat_ms() when the settings are to be written; 0: nothing to write */

static int view_bad(const fr_view_t *w)
{
    if (w->func == FR_SKETCH)            /* (its first 16 bytes are the drawing: any value is a drawing) */
        return w->edge >= FR_NEDGE || w->detail >= FR_SK_N || w->rsv > 2;
    return w->func >= FR_NFUNC || w->edge >= FR_NEDGE || w->detail > FR_DETAIL_MAX || w->morph > FR_MORPH_MAX ||
           w->morph2 > FR_MORPH_MAX || w->zoom < FR_ZOOM_LO ||
           w->zoom > fr_zoom_max(w->func) || !(w->y == w->y) || w->y > 8.0f || w->y < -8.0f;
}

static void view_default(slot_t *s, int v) { pre_view_default(&s->view[v], V_PW[v]); }
/* (Appendix N.5) the least ZOOM of window v: an LFO's, ARP's or SEQ's basic shape out to 8 cycles; an oscillator's 0
 * (more cycles in a table would only be octaves up) */
static int zoom_lo(int v, int func) { return is_osc(v) ? 0 : fr_zoom_min(func); }

static void slot_defaults(slot_t *s)
{
    int i;
    for (i = 0; i < NVIEW; i++)
        view_default(s, i);
    for (i = 0; i < NPARAM; i++)
        if (REG[i].scope != SC_GLOBAL)
            s->val[i] = REG[i].def;
    __builtin_memset(s->mtx, 0, sizeof s->mtx);
    __builtin_memset(s->rec, 0, sizeof s->rec);
}

static void glob_defaults(void)
{
    int i;
    for (i = 0; i < NPARAM; i++)
        if (REG[i].scope == SC_GLOBAL)
            glob[i] = REG[i].def;
}

static void slot_sanitise(slot_t *s)
{
    int i;
    for (i = 0; i < NVIEW; i++)          /* (a live function: an oscillator's only) */
        if (view_bad(&s->view[i]) || (!is_osc(i) && s->view[i].func >= FR_NWIN &&
                                      !(is_lfo(i) && s->view[i].func == FR_CHAOS)))   /* (an LFO's CHAOS: yes) */
            view_default(s, i);
    for (i = 0; i < NPARAM; i++)
        if (pv(s, i) < REG[i].lo || pv(s, i) > REG[i].hi)
            pset(s, i, REG[i].def);
    s->val[P_ENGINE] = (int16_t)eng(slot_of(s));   /* (what it is saved as) */
    for (i = 0; i < PRE_ROWS; i++)
        if (s->mtx[i].src >= NMS || s->mtx[i].depth < -100 || s->mtx[i].depth > 100 ||
            (s->mtx[i].dst_lo | s->mtx[i].dst_hi << 8) >= NPARAM)
            s->mtx[i].src = MS_OFF;
}

/* (Appendix T) the settings are read and written through fz_io (the bank buffer, never kept across frames): no
 * buffer of their own */
_Static_assert(sizeof(fz_settings_t) <= PLAT_STORE_MAX, "the settings fit an object");
#define SETIO (*(fz_settings_t *)(void *)fz_io)
extern uint8_t fz_io[PLAT_STORE_MAX];

static void settings_load(void)
{
#define u SETIO
    int i, s, n;
    glob_defaults();
    for (s = 0; s < NSLOTS; s++) {
        slot_defaults(&slot[s]);
        slot[s].preset = 1;              /* (each its engine's first) */
        slot[s].dirty = 0;
        name_set(&slot[s], "INIT");
        theme_x[s] = 0xFF;               /* (themes_init gives them colours) */
        slot_col[s][0] = slot_col[s][1] = 0xFF;   /* (cols_init: their theme's) */
    }
    ed_slot = 0;
    banks_made = 0;
    for (s = 0; s < NSLOTS; s++) {       /* (Appendix T) no song: every entry END, 4 bars */
        song_on[s] = 0;
        sg[s].run = sg[s].rest = 0;
        for (i = 0; i < SONG_N; i++) {
            song[s][i].pre = SONG_END;
            song[s][i].bars = 4;
            song_seq[s][i] = SQ_OWN;
        }
    }
    n = plat_store_load(OBJ_SETTINGS, &u, sizeof u);
    if (n == (int)SET_SIZE && u.magic == SET_MAGIC && u.size == SET_SIZE && u.nparam == NPARAM) {
        for (i = 0; i < NPARAM; i++)
            if (REG[i].scope == SC_GLOBAL)
                glob[i] = u.g[i];
        for (s = 0; s < NSLOTS; s++) {
            if (u.preset[s] >= 1 && u.preset[s] <= NPRESETS)
                slot[s].preset = u.preset[s];
            if (s)
                theme_x[s] = u.theme[s];
        }
        ed_slot = (uint8_t)(u.ed_slot < NSLOTS ? u.ed_slot : 0);
        banks_made = u.banks_made;
        __builtin_memcpy(sk_keep, u.sk, sizeof sk_keep);
        __builtin_memcpy(slot_col, u.col, sizeof slot_col);
        for (i = 0; i < 4; i++)
            sc_set[i] = (uint8_t)(u.scope[i] < SC_N[i] ? u.scope[i] : 0);
        for (s = 0; s < NSLOTS; s++) {
            song_on[s] = (uint8_t)(u.song_on[s] != 0);
            for (i = 0; i < SONG_N; i++) {
                song_ent_t e = u.song[s][i];
                if (e.pre <= SONG_SAME && e.bars >= 1 && e.bars <= SONG_BARS)
                    song[s][i] = e;
                if (u.song_seq[s][i] < SQ_END)
                    song_seq[s][i] = u.song_seq[s][i];
            }
        }
    }
    for (s = 0; s < NSLOTS; s++)
        slot_sanitise(&slot[s]);
#undef u
}

static int settings_save(void)
{
#define st SETIO
    int i, s;
    set_due = 0;
    __builtin_memset(&st, 0, SET_SIZE);  /* (fz_io: what it held before) */
    st.magic = SET_MAGIC;
    st.size = (uint16_t)SET_SIZE;
    st.nparam = NPARAM;
    for (s = 0; s < 4; s++) {
        st.preset[s] = (uint8_t)(s < NSLOTS ? slot[s].preset : s + 1);
        st.theme[s] = (uint8_t)(s < NSLOTS && s ? theme_x[s] : 0);
    }
    st.ed_slot = ed_slot;
    st.banks_made = banks_made;
    __builtin_memcpy(st.sk, sk_keep, sizeof sk_keep);
    __builtin_memcpy(st.col, slot_col, sizeof slot_col);
    __builtin_memcpy(st.scope, sc_set, sizeof st.scope);
    for (s = 0; s < NSLOTS; s++)
        st.song_on[s] = song_on[s];
    __builtin_memcpy(st.song, song, sizeof song);
    __builtin_memcpy(st.song_seq, song_seq, sizeof song_seq);
    for (i = 0; i < NPARAM; i++)
        st.g[i] = (int16_t)(REG[i].scope == SC_GLOBAL ? glob[i] : 0);
    return plat_store_save(OBJ_SETTINGS, &st, st.size);
#undef st
}

static void settings_touch(void)         /* write the settings soon (not at every detent: the flash wears) */
{
    set_due = plat_ms() + SET_WAIT_MS;
    if (!set_due)
        set_due = 1;
}
