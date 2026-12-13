/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: the preset banks in the store: loading, saving, the factory set, names.
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* ================================================================= presets */
/* A bank as it is read or written: 4 presets. Lent to a restore (APP_BACKUP_BUF), so never kept across frames. */
uint8_t fz_io[PLAT_STORE_MAX] __attribute__((aligned(4)));
#define BK ((bank_t *)(void *)fz_io)
/* slot g's bank b (Appendix F): slot 1 objects 2..9, slot 2 10..17, slot 3 18..25, slot 4 26..29 and 30..33 */
static uint32_t bank_obj(int g, int b)
{
    static const uint8_t OBJ0[NSLOTS] = {OBJ_BANK0, OBJ_BANK0 + 8, OBJ_EBANK0, OBJ_EBANK0 + 8};
    return (uint32_t)(g == NSLOTS - 1 && b >= 4 ? OBJ_XBANK0 + b - 4 : OBJ0[g & 3] + b);
}
static char pre_names[NALLPRE][PRE_NAME];   /* every preset's name: PRESET and SAVE read no flash */
static preset_t pre_tmp;                 /* a slot's working copy on its way to a bank (Appendix P: or a preset coming
                                            in over SysEx, its two parts) */
static void frx_rx_drop(void);            /* (Appendix P) pre_tmp taken for something else: a dump half in is lost */
static preset_t pre_undo;                /* the edited slot before RANDOMIZE (section 6.12) */
static uint8_t undo_dirty, undo_slot;
static uint32_t rng_state;               /* xorshift32: the first run's draw, then RANDOMIZE's */

static int pre_engine(const preset_t *p) { return p->nvals > P_ENGINE ? p->val[P_ENGINE] : ENG_FRACTAL; }

static void pre_init_eng(preset_t *p, int e)   /* INIT for engine e */
{
    pre_init(p);
    p->val[P_ENGINE] = (int16_t)e;
    if (e == ENG_DRUMS) {                /* the sequencer on (PLAY starts it); the bus open and clean */
        p->val[P_SEQ_ON] = 1;
        p->val[P_CUT] = 127;
        p->val[P_RES] = 0;
        p->val[P_DRIVE] = 0;
    }
    pre_seal(p);
}

/* The factory set: slots 1-3 (Appendix R) 96 named sounds, each made by its recipe (factory.c); DRUMS (Appendix H):
 * the 16 kits' patterns (twice), each with its sounds drawn, from a seed (each remake a new one). ENV + GLO, then
 * PLAY (Appendix N.5) draws slots 1-3 at random instead: the FRACTAL engine's draw, OSC1 a STRING in most of slot 2's
 * and a CHAOS in most of slot 3's, under the names they had */
#define FAC_GEN 1                        /* banks_made: the factory set's generation (v3's first; a later one remakes
                                            every bank once) */
static uint32_t fac_seed = 0x2F6B1D35u;  /* the set's draws (a new one each power-on and remake; the harness: this) */

/* DRM_FACTORY's generated tracks ("G" and "E"), marked in P_DFUNC0 while a kit is made, then drm_tracks makes them
 * each track's FUNCTION: GROOVE (the SEQ window's function on the track itself, an eighth further on each, the window's
 * ZOOM; the GROOVE tracks' densities the sequence's DENSITY) or EUCLID (its hits measured from that DENSITY) */
#define DRM_G 1
#define DRM_E 2
static void drm_tracks(preset_t *p)
{
    fr_view_t w;
    int tr, n = 0, sum = 0, d;
    pre_view_get(p, PW_SEQ, &w);
    for (tr = 0; tr < SYN_TRACKS; tr++)
        if (p->val[P_DFUNC0 + tr] == DRM_G) {
            sum += p->val[P_DDENS0 + tr];
            n++;
        }
    d = n ? (sum + n / 2) / n : 50;
    p->val[P_SDENS] = (int16_t)d;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int f = p->val[P_DFUNC0 + tr], g = p->val[P_DDENS0 + tr];
        p->val[P_DX0 + tr] = (int16_t)(16 * tr);
        if (f == DRM_G) {
            p->val[P_DFUNC0 + tr] = (int16_t)(DF_FRAC0 + (w.func < DF_N - DF_FRAC0 ? w.func : FR_WEIER));
            p->val[P_DDENS0 + tr] = (int16_t)(w.zoom < 0 ? 0 : w.zoom > 100 ? 100 : w.zoom);
        } else if (f == DRM_E) {
            g -= d - 50;
            p->val[P_DFUNC0 + tr] = DF_EUCLID;
            p->val[P_DDENS0 + tr] = (int16_t)(g < 0 ? 0 : g > 100 ? 100 : g);
        } else {
            p->val[P_DFUNC0 + tr] = DF_RECORD;
        }
    }
}

/* DRUMS' factory kits (presets 1..16; 17..32 INIT). Each track: its steps ('.' off, 'x' a hit, 'X' an accent), or
 * "G<density>" (GROOVE) or "E<density>[+rotate]" (EUCLID); then the steps, the GROOVE window's function, each track's
 * TUNE, DECAY and TONE, and the delay's mix (0: off). Kits 9..16 (Appendix F) also shape their drums: DRM_SHAPE */
static const struct {
    const char *name;
    const char *tr[SYN_TRACKS];
    uint8_t steps, func;
    int8_t tune[SYN_TRACKS];
    uint8_t dec[SYN_TRACKS], tone[SYN_TRACKS], dly;
} DRM_FACTORY[PRE_FACTORY] = {
    {"BASIC BEAT",
     {"X...x...X...x...", "....X.......X...", "", "x.x.x.x.x.x.x.x.", "..x...x...x...x.", "", "", ""}, 16, FR_WEIER,
     {0, 0, 0, 0, 0, 0, 0, 0}, {50, 40, 40, 25, 40, 50, 40, 40}, {40, 50, 50, 60, 60, 30, 30, 60}, 0},
    {"BROKEN TAKAGI",
     {"X.....x...x.....", "....X..x.x..X...", "", "G60", "..............x.", "", "G25", ""}, 16, FR_TAKAGI,
     {0, 2, 0, 0, 0, 0, 5, 0}, {45, 35, 40, 20, 45, 50, 30, 40}, {45, 60, 50, 70, 60, 30, 50, 60}, 0},
    {"EUCLID TRIBE", {"E25", "E19+4", "", "E63", "", "E31+2", "E44+1", "E19+6"}, 16, FR_WEIER,
     {-2, 0, 0, 0, 0, -3, 4, 0}, {55, 35, 40, 20, 40, 60, 30, 45}, {35, 40, 50, 55, 60, 40, 40, 50}, 15},
    {"GROOVE ENGINE", {"G35", "....X.......X...", "", "G70", "", "G15", "G20", "G25"}, 16, FR_RIEMANN,
     {0, 0, 0, 0, 0, 0, 0, 0}, {50, 40, 40, 25, 40, 50, 40, 40}, {40, 50, 50, 60, 60, 30, 30, 60}, 0},
    {"LOW KOCH",
     {"X.........X.....", "........X.......", "", "..x...x...x...x.", "", "", "......x.......x.", "x..x..x..x..x..."},
     16, FR_WEIER, {-5, -2, 0, 0, 0, -4, 0, -12}, {80, 50, 40, 20, 40, 60, 40, 30}, {25, 35, 50, 50, 60, 30, 40, 40},
     35},
    {"SPARSE CANTOR", {"X.......x.......", "", "....x.......x...", "E38", "", "", "G15", "E19+3"}, 16, FR_CANTOR,
     {0, 0, 0, 3, 0, 0, 7, 5}, {60, 40, 50, 15, 40, 50, 25, 35}, {30, 50, 45, 70, 60, 30, 60, 70}, 20},
    {"BOOM BAP",
     {"X......x..X.....", "....X.......X...", "", "x.x.x.x.x.x.x.xx", "", "", "...........x....", ""}, 16, FR_WEIER,
     {-2, -3, 0, 0, 0, 0, 0, 0}, {60, 55, 40, 20, 40, 50, 40, 40}, {30, 35, 50, 45, 60, 30, 30, 60}, 0},
    {"JULIA SHUFFLE", {"X.....X.x...", "...X.....X..", "", "x.xx.xx.xx.x", "", "......x.....", "G30", ""}, 12, FR_JULIA,
     {0, 0, 0, 0, 0, -2, 3, 0}, {50, 40, 40, 20, 40, 45, 30, 40}, {40, 55, 50, 65, 60, 30, 45, 60}, 0},
    {"TRAP FRACTAL",
     {"X......X..X.....", "........X.......", "........X.......", "E75", "", "", "...x.......x....", ""}, 16, FR_WEIER,
     {-3, 0, 0, 2, 0, 0, 5, 0}, {85, 40, 45, 15, 40, 50, 30, 40}, {30, 55, 50, 65, 60, 30, 50, 60}, 0},
    {"TECHNO RIEMANN", {"X...X...X...X...", "", "....X.......X...", "x...x...x...x...", "..X...X...X...X.", "", "G20",
     ""}, 16, FR_RIEMANN, {0, 0, 0, 0, 0, 0, 0, 0}, {55, 40, 35, 20, 30, 50, 30, 40}, {35, 50, 55, 60, 65, 30, 40, 60},
     10},
    {"SNAPPY BREAKS", {"X.........X.....", "....X..x.X..X..x", "", "x.xxx.x.x.xxx.x.", "", "", "", ""}, 16, FR_TAKAGI,
     {0, 2, 0, 0, 0, 0, 0, 0}, {50, 35, 40, 15, 40, 50, 40, 40}, {45, 65, 50, 70, 60, 30, 30, 60}, 0},
    {"DUB CHAOS", {"X.......X.......", "....x.......x...", "", "", "..x.......x.....", "E19+5", "......x.......x.", ""},
     16, FR_FBM, {-4, -2, 0, 0, -2, -5, 0, 0}, {70, 45, 40, 20, 55, 70, 40, 40}, {25, 30, 50, 45, 50, 25, 35, 50}, 45},
    {"SOFT BRUSH", {"X.......X...x...", "x.xxx.xxx.xxx.xx", "", "x.x.x.x.x.x.x.x.", "", "", "", ""}, 16, FR_CANTOR,
     {0, 0, 0, 0, 0, 0, 0, 0}, {45, 30, 40, 15, 40, 50, 40, 40}, {30, 70, 50, 40, 60, 30, 30, 60}, 15},
    {"HOUSE CANTOR", {"X...X...X...X...", "", "....X.......X...", "x...x...x...x...", "..X...X...X...X.", "", "G30",
     "G20"}, 16, FR_CANTOR, {0, 0, 0, 0, 0, 0, 2, 7}, {50, 40, 40, 20, 35, 50, 30, 30},
     {40, 50, 50, 60, 60, 30, 45, 55}, 15},
    {"ZAP KIT", {"X..x..X...x..X..", "....X.......X...", "", "x.x.x.x.x.x.x.x.", "", "..x.....x.x.....", "E25", ""},
     16, FR_SHIP, {0, 0, 0, 0, 0, 3, 0, 0}, {45, 35, 40, 20, 40, 45, 30, 40}, {40, 55, 50, 60, 60, 35, 50, 60}, 0},
    {"GLITCH EUCLID", {"E31", "E19+4", "E13+9", "E69", "E19+2", "E25+3", "E38+1", "E44+5"}, 16, FR_JULIA,
     {0, 0, 0, 0, 0, 0, 0, 7}, {45, 35, 30, 15, 35, 45, 25, 35}, {40, 50, 60, 70, 60, 30, 55, 60}, 10},
};
/* kits 9..16's SHAPE and COLOR, each track (the others: 0, VELO 100): SWEEP, BEND, SNAP, NOISE, ATTACK, VELO */
static const struct { int8_t swp[SYN_TRACKS], bend[SYN_TRACKS], snap[SYN_TRACKS], nois[SYN_TRACKS], atk[SYN_TRACKS],
                      vel[SYN_TRACKS]; } DRM_SHAPE[PRE_FACTORY - 8] = {
    {{30, 0, 0, 0, 0, 0, 10, 0}, {20, 0, 0, 0, 0, 0, 0, 0}, {10, 20, 0, 0, 0, 0, 30, 0}, {0, 0, 0, 0, 0, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 60, 100, 100, 100, 100}},
    {{0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {20, 0, 10, 0, 0, 0, 0, 0}, {0, 0, 0, 10, 0, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 100, 100, 100, 100, 100}},
    {{0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {40, 50, 0, 20, 0, 0, 0, 0}, {0, 15, 0, 0, 0, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 100, 100, 100, 100, 100}},
    {{10, 0, 0, 0, 0, 25, 0, 0}, {0, 0, 0, 0, 0, 10, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {0, 10, 0, 0, -10, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 100, 100, 100, 100, 100}},
    {{0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {0, 20, 0, -15, 0, 0, 0, 0},
     {10, 40, 0, 15, 0, 0, 0, 0}, {70, 60, 100, 50, 100, 100, 100, 100}},
    {{0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {15, 0, 0, 0, 0, 0, 20, 0}, {0, 0, 10, 0, 0, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 80, 100, 100, 100, 100}},
    {{45, 40, 0, 0, 0, 40, 35, 0}, {-20, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 100, 100, 100, 100, 100}},
    {{0, 0, 0, 0, 0, 0, -20, 20}, {0, 0, 0, 0, 0, 0, 0, -15}, {0, 0, 0, 0, 0, 0, 60, 0}, {0, 0, 0, 0, 0, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 100, 100, 100, 100, 100}},
};

static void pre_drum_put(preset_t *p, int tr, int i, int v)   /* (as drum_put, on a stored preset) */
{
    int b = tr * SYN_MAX_STEPS + i;
    uint8_t *r = &((uint8_t *)p->rec)[b >> 2];
    *r = (uint8_t)((*r & ~(3u << ((b & 3) * 2))) | (uint32_t)(v & 3) << ((b & 3) * 2));
}

static void drm_factory(preset_t *p, int n)   /* DRUMS' preset n (0..31) as its first run makes it */
{
    int tr, i;
    pre_init_eng(p, ENG_DRUMS);
    if (n < PRE_FACTORY) {
        fr_view_t w;
        pre_view_default(&w, PW_SEQ);
        fr_defaults(&w, DRM_FACTORY[n].func);
        pre_view_put(p, PW_SEQ, &w);
        p->val[P_SSTEPS] = DRM_FACTORY[n].steps;
        for (tr = 0; tr < SYN_TRACKS; tr++) {
            const char *t = DRM_FACTORY[n].tr[tr];
            p->val[P_DTUNE0 + tr] = DRM_FACTORY[n].tune[tr];
            p->val[P_DDEC0 + tr] = DRM_FACTORY[n].dec[tr];
            p->val[P_DTONE0 + tr] = DRM_FACTORY[n].tone[tr];
            if (n >= 8) {
                p->val[P_DSWP0 + tr] = DRM_SHAPE[n - 8].swp[tr];
                p->val[P_DBEND0 + tr] = DRM_SHAPE[n - 8].bend[tr];
                p->val[P_DSNAP0 + tr] = DRM_SHAPE[n - 8].snap[tr];
                p->val[P_DNOIS0 + tr] = DRM_SHAPE[n - 8].nois[tr];
                p->val[P_DATK0 + tr] = DRM_SHAPE[n - 8].atk[tr];
                p->val[P_DVEL0 + tr] = DRM_SHAPE[n - 8].vel[tr];
            }
            if (t[0] == 'G' || t[0] == 'E') {   /* a generated track: its density, and its rotation */
                int d = 0, r = 0;
                for (i = 1; t[i] >= '0' && t[i] <= '9'; i++)
                    d = d * 10 + t[i] - '0';
                if (t[i] == '+')
                    for (i++; t[i] >= '0' && t[i] <= '9'; i++)
                        r = r * 10 + t[i] - '0';
                p->val[P_DFUNC0 + tr] = t[0] == 'G' ? DRM_G : DRM_E;   /* (drm_tracks) */
                p->val[P_DDENS0 + tr] = (int16_t)d;
                p->val[P_DROT0 + tr] = (int16_t)r;
            } else {
                for (i = 0; t[i] && i < SYN_MAX_STEPS; i++)
                    pre_drum_put(p, tr, i, t[i] == 'X' ? 2 : t[i] == 'x' ? 1 : 0);
            }
        }
        p->val[P_DLY_ON] = DRM_FACTORY[n].dly > 0;
        p->val[P_DMIX] = DRM_FACTORY[n].dly;
        pre_name(p, DRM_FACTORY[n].name);
        drm_tracks(p);
    }
    pre_fx_on(p);
    pre_seal(p);
}

static void fac_named(preset_t *p, int g, int n);   /* (factory.c) slot g's preset n as its recipe makes it */

/* slot g's preset n (0..31) in the factory set: slots 1-3 (Appendix R) the named sounds (factory.c), or (drawn: ENV +
 * GLO, then PLAY) a random draw */
static void slot_factory(preset_t *p, int g, int n, int drawn)
{
    uint32_t rng = f_hash(fac_seed ^ ((uint32_t)g * 0x9E3779B9u) ^ ((uint32_t)(n + 1) * 0x85EBCA6Bu));
    if (!rng)
        rng = 1u;
    if (eng(g) == ENG_DRUMS) {
        drm_factory(p, n % PRE_FACTORY);   /* a kit's patterns; its sounds drawn */
#if defined(PLAT_HOST) && !defined(APP_STEM)   /* (host/stem.c, the stem renderer: the FM-1's own set) */
        if (n == 0) {                    /* the harness: preset 1 the first kit as it is (18_drums, drum_check) */
            pre_seal(p);
            return;
        }
#endif
        pre_randomize(p, &rng, 1, n % NPRESETS * 100 / (NPRESETS - 1));   /* (Appendix N.7: stranger as n grows) */
        pre_random_name(p, &rng, 1);
    } else {
        pre_init_eng(p, ENG_FRACTAL);
#if defined(PLAT_HOST) && !defined(APP_STEM)
        if (n == 16) {                   /* the harness: preset 17 stays INIT, the tests' known starting sound */
            pre_seal(p);
            return;
        }
#endif
        if (!drawn) {                    /* (Appendix R) the named sound */
            fac_named(p, g, n);
            return;
        }
        pre_randomize(p, &rng, 0, n % NPRESETS * 100 / (NPRESETS - 1));   /* (Appendix N.7: 1-8 plain .. 25-32 wild) */
        if (g == 1 && rng_range(&rng, 0, 99) < 60)
            pre_random_func(p, PW_OSC, FR_STRING, &rng);
        else if (g == 2 && rng_range(&rng, 0, 99) < 60)
            pre_random_func(p, PW_OSC, FR_CHAOS, &rng);
        pre_random_name(p, &rng, 0);
    }
    pre_seal(p);
}

/* (Appendix O) the main loop's scratch, in RAM (the pool is full): a window being finished (win_publish) or a SysEx
 * frame being sent; never both at once */
#define SX_MAXF 642u                     /* (Appendix P) a SysEx frame, F0 .. F7: fm1-base takes 640 between them */
static union {
    float raw[SYN_TABLE];
    uint8_t sx[SX_MAXF];                 /* (Appendix P) a SysEx frame being sent (app.c frx_end) */
} fz_scr;
#define fz_raw fz_scr.raw
/* slot g's bank b into fz_io (a preset that won't read, or another engine's: INIT); 1: it was there */
static int bank_read(int g, int b)
{
    int n = plat_store_load(bank_obj(g, b), fz_io, sizeof fz_io), i;
    int ok = n == (int)sizeof(bank_t) && BK->magic == BANK_MAGIC && BK->size == sizeof(bank_t) &&
             BK->count == PRE_PER_BANK;
    for (i = 0; i < PRE_PER_BANK; i++) {
        if (ok)
            pre_upgrade(&BK->p[i]);      /* (v3.1) */
        if (!ok || !pre_ok(&BK->p[i]) || pre_engine(&BK->p[i]) != eng(g))
            pre_init_eng(&BK->p[i], eng(g));
    }
    return ok;
}

static int bank_write(int g, int b)
{
    BK->magic = BANK_MAGIC;
    BK->size = (uint16_t)sizeof(bank_t);
    BK->count = PRE_PER_BANK;
    return plat_store_save(bank_obj(g, b), fz_io, sizeof(bank_t));
}

static void names_from_bank(int g, int b)
{
    int i;
    for (i = 0; i < PRE_PER_BANK; i++) {
        char *n = pre_names[g * NPRESETS + b * PRE_PER_BANK + i];
        __builtin_memcpy(n, BK->p[i].name, PRE_NAME);
        n[PRE_NAME_MAX] = 0;
    }
}

static uint8_t bank_found[NSLOTS];       /* each slot's banks found in the store (bit b: bank b; names_load) */

static int names_load(void)              /* the name table from every slot's banks; the banks found in all */
{
    int g, b, n = 0;
    for (g = 0; g < NSLOTS; g++) {
        bank_found[g] = 0;
        for (b = 0; b < NBANKS; b++) {
            int ok = bank_read(g, b);
            bank_found[g] = (uint8_t)(bank_found[g] | ok << b);
            n += ok;
            names_from_bank(g, b);
        }
    }
    return n;
}

/* slot g's banks in mask (bit b: bank b), as its first run makes them */
#ifdef PLAT_HOST
static int rnd_changed, rnd_named;       /* (the harness) randomize_all: presets whose values changed; names kept */
#endif
static void slot_banks_make(int g, uint32_t mask, int keep_names)
{
    int b, i;
    for (b = 0; b < NBANKS; b++)
        if (mask >> b & 1u) {
#ifdef PLAT_HOST
            static int16_t was[PRE_PER_BANK][PRE_MAXVALS];
            if (keep_names) {
                bank_read(g, b);
                for (i = 0; i < PRE_PER_BANK; i++)
                    __builtin_memcpy(was[i], BK->p[i].val, sizeof was[i]);
            }
#endif
            for (i = 0; i < PRE_PER_BANK; i++) {
                int n = b * PRE_PER_BANK + i;
                slot_factory(&BK->p[i], g, n, keep_names);
                if (keep_names) {        /* (Appendix N.5) new sounds under the names they had */
                    char nm[PRE_NAME + 1];
                    __builtin_memcpy(nm, pre_names[g * NPRESETS + n], PRE_NAME);
                    nm[PRE_NAME] = 0;
                    pre_name(&BK->p[i], nm);
                    pre_seal(&BK->p[i]);
#ifdef PLAT_HOST
                    rnd_changed += __builtin_memcmp(was[i], BK->p[i].val, sizeof was[i]) != 0;
                    rnd_named += __builtin_memcmp(nm, BK->p[i].name, PRE_NAME) == 0;
#endif
                }
            }
            bank_write(g, b);
            names_from_bank(g, b);
            bank_found[g] = (uint8_t)(bank_found[g] | 1u << b);
        }
}

static void name_of(int g, int n, char *o)   /* slot g's preset n's name, terminated */
{
    int i;
    const char *m = pre_names[g * NPRESETS + (n - 1) % NPRESETS];
    for (i = 0; i < PRE_NAME && m[i]; i++)
        o[i] = m[i];
    o[i] = 0;
}

static void slot_to_pre(const slot_t *s, preset_t *p)
{
    int i;
    pre_init(p);
    for (i = 0; i < NPARAM; i++)
        if (REG[i].scope == SC_PRESET)
            p->val[i] = s->val[i];
    for (i = 0; i < NVIEW; i++)
        pre_view_put(p, V_PW[i], &s->view[i]);
    for (i = 0; i < PRE_ROWS; i++)
        pre_row_put(p, i, &s->mtx[i]);
    __builtin_memcpy(p->rec, s->rec, sizeof p->rec);
    pre_name(p, s->name);
    pre_seal(p);
}

static void pre_to_slot(const preset_t *p, slot_t *s)   /* (values a preset doesn't have: their defaults) */
{
    int i;
    if (s >= slot && s < slot + NSLOTS)  /* (Appendix T.2) its preset's own sequence */
        sq_cur[s - slot] = SQ_OWN;
    for (i = 0; i < NPARAM; i++)
        if (REG[i].scope == SC_PRESET)
            s->val[i] = i < p->nvals ? p->val[i] : REG[i].def;
    for (i = 0; i < NVIEW; i++)
        pre_view_get(p, V_PW[i], &s->view[i]);
    for (i = 0; i < PRE_ROWS; i++)
        pre_row_get(p, i, &s->mtx[i]);
    __builtin_memcpy(s->rec, p->rec, sizeof s->rec);
    for (i = 0; i < PRE_NAME_MAX && p->name[i]; i++)
        s->name[i] = p->name[i];
    s->name[i] = 0;
    slot_sanitise(s);
    disc_init(s);
    for (i = 0; i < NVIEW; i++) {
        s->vdirty[i] = 1;
        s->want[i] = s->view[i];
    }
}

static void pre_keep_seq(const preset_t *p)   /* p into the edited slot, which keeps saying whose sequence it has */
{
    uint8_t c = sq_cur[ed_slot];
    pre_to_slot(p, ES);
    sq_cur[ed_slot] = c;
}

static void slot_from_preset(int si, int n)   /* slot si's preset n into its working copy, clean */
{
    bank_read(si, (n - 1) / PRE_PER_BANK);
    pre_to_slot(&BK->p[(n - 1) % PRE_PER_BANK], &slot[si]);
    slot[si].preset = (uint8_t)n;
    slot[si].dirty = 0;
}
