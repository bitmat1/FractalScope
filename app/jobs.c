/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: the fractal jobs: windows evaluated in slices in the main loop, published to the engine.
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* ============================================================ fractal jobs */
/* Each window keeps its unfolded values (the cache: before the window's placement and EDGE). A change follows the
 * cheapest path that gives the same result (docs/PLAN-V2.md section 6.11): re-finish the cache (Y, EDGE), slide it
 * (X by whole samples: only the new points), or build it in full. An oscillator's full build (512 points) is
 * sliced over frames, one at a time for every slot, the edited slot first; the others' (256 points) are whole.
 * A live function's window (STRING, CHAOS) is only a picture: the voices play it, so no table is published.
 * Finished tables are published by a pointer swap; the render crossfades the oscillator's over about the time
 * between swaps, gliding across a slide's shift (synth.h syn_set_osc, the tag), so an oscillator table is only ever
 * written into a buffer the render no longer reads (syn_osc_uses). */
#define SMALL_N 256u
#define SETTLE_MS 500u                   /* after a slide: a full build this long after the movement stops */
static float fz_unf[NHYB][SYN_OSC][SYN_TABLE] PLAT_POOL;     /* slots 1-3's oscillator windows, unfolded */
static float fz_sunf[NSLOTS][NSMALL][SMALL_N] PLAT_POOL;      /* its LFO1, LFO2, ARP, SEQ, LFO3 windows, unfolded */
#define NMIP 2                           /* each oscillator's tables: playing and fading out (a new one waits for the
                                            fade) */
static syn_tab_t fz_mip[NHYB][SYN_OSC][NMIP][SYN_MIP_ALLOC] PLAT_POOL;   /* (int16: Appendix G) */
static syn_tab_t fz_mipx[SYN_OSC][SYN_MIP_ALLOC] PLAT_POOL;  /* a third for each oscillator, any slot's that is free:
                                                                 a window that glides (an LFO on X) then always has
                                                                 one waiting as a fade ends */
static float osc_tag[NHYB][SYN_OSC];     /* the next table's phase tag (synth.h syn_set_osc): a slide adds its shift */
/* each LFO's table (x SYN_LQ; Appendix O: int16, one buffer, rewritten in place: the render reads one value a chunk,
 * so a table rewritten under it gives at most one chunk's value between the old curve and the new) */
static int16_t fz_lfo[NSLOTS][SYN_NLFO][SYN_LFO_N] PLAT_POOL;
static float fz_grv[SYN_EXC_N] PLAT_POOL;    /* DRUMS' GROOVE window as a tone (one buffer, for the pool: a hit while
                                               * it is rewritten may read old and new, a table blended) */
static struct {
    fr_ctx_t c;
    uint32_t pos;
    uint8_t busy, slot, view, done;      /* view: an oscillator's; done: evaluated, waiting for a free table */
} job;

static uint32_t n_slide, n_refin, n_full;   /* the paths taken by the edited slot's windows, counted (the harness's
                                               checks; Appendix O: another slot's own modulation not counted) */

static float *win_cache(slot_t *s, int v)
{
    int si = slot_of(s);
    return big(s, v) ? fz_unf[si][osc_of(v)] : fz_sunf[si][small_of(v)];
}
static uint32_t win_n(const slot_t *s, int v) { return big(s, v) ? SYN_TABLE : SMALL_N; }

static int view_same(const fr_view_t *a, const fr_view_t *b)
{
    if (a->func == FR_SKETCH || b->func == FR_SKETCH)   /* (a drawing's bytes: compared as bytes) */
        return !__builtin_memcmp(a, b, sizeof *a);
    return a->x == b->x && a->y == b->y && a->zoom == b->zoom && a->morph == b->morph && a->morph2 == b->morph2 &&
           a->func == b->func && a->edge == b->edge && a->detail == b->detail;
}

static uint32_t x_step(const fr_view_t *w, uint32_t n)   /* one of n samples across the window, in Q32 */
{
    return (uint32_t)(f_exp2(-(float)w->zoom / (float)FR_ZOOM_PER_OCT) * (F_Q32 / (float)n) + 0.5f);
}

static syn_tab_t *free_mip(int si, int o)   /* oscillator o's table buffer the render doesn't read (0: none yet) */
{
    int b;
    for (b = 0; b < NMIP; b++)
        if (!syn_osc_uses(si, o, fz_mip[si][o][b]))
            return fz_mip[si][o][b];
    for (b = 0; b < NHYB; b++)           /* the shared third: no slot's oscillator o reads it */
        if (syn_osc_uses(b, o, fz_mipx[o]))
            return 0;
    return fz_mipx[o];
}

static void copy_f(float *d, const float *s, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        d[i] = s[i];
}

static int win_publish(slot_t *s, int v)  /* the cache, finished, into the engine (0: no free table yet) */
{
    int si = slot_of(s), j, steps;
    uint32_t n = win_n(s, v);
    fr_ctx_t *c = wctx(s, v);
    const fr_norm_t *nm = &wwin(s, v)->nm;
    syn_pattern_t *pat = &syn_pat[si];
    float mean;
    if (big(s, v)) {
        int o = osc_of(v);
        syn_tab_t *dst;
        if (c->live) {                   /* STRING, CHAOS: the picture alone (the voices play the function) */
            copy_f(fz_raw, win_cache(s, v), n);
            fr_finish(c, fz_raw, n, nm, wcols(s, v));
            return 1;
        }
        if (!(dst = free_mip(si, o)))
            return 0;
        copy_f(fz_raw, win_cache(s, v), n);
        mean = fr_finish(c, fz_raw, n, nm, wcols(s, v));   /* (the DC: taken off in the table) */
        syn_build_mip(dst, fz_raw, mean);
        syn_mip_tag_set(dst, osc_tag[si][o]);
        syn_par[si].osc[o].noise = fr_noise_segs(&c->v);   /* NOISE: played as fresh noise (a word: no tearing) */
        syn_set_osc(si, o, dst);         /* published: the next block plays it */
        return 1;
    }
    copy_f(fz_raw, win_cache(s, v), n);
    mean = fr_finish(c, fz_raw, n, nm, wcols(s, v));
    if (is_lfo(v)) {
        int k = lfo_of(v);
        int16_t *t = fz_lfo[si][k];
        for (j = 0; j < SYN_LFO_N; j++)
            t[j] = (int16_t)f_clamp(fz_raw[j] * SYN_LQ, -SYN_LQ, SYN_LQ);
        /* (Appendix J) CHAOS: the synth runs a Lorenz attractor in place of the table (the table is its picture) */
        syn_par[si].lfo_rho[k] = 25.0f + 0.03f * (float)(c->v.morph > FR_MORPH_MAX ? FR_MORPH_MAX : c->v.morph);
        syn_par[si].lfo_shape[k] = (float)(c->v.morph2 > FR_MORPH_MAX ? FR_MORPH_MAX : c->v.morph2) * 0.001f;
        syn_par[si].lfo_seed[k] = fr_seed(&c->v);
        syn_par[si].lfo_drive[k] = fr_drive(&c->v);
        syn_par[si].lfo_cha[k] = c->v.func == FR_CHAOS;
        syn_set_lfo(si, k, t);
    } else if (v == V_ARP) {
        steps = pd(s, P_ASTEPS);
        for (j = 0; j < steps; j++)
            pat->arp_v[j] = s->arp_v[j] = fr_value(c, ((float)j + 0.5f) / (float)steps - 0.5f, nm);
    } else {
        float rough[SYN_MAX_STEPS];
        steps = pd(s, P_SSTEPS);
        for (j = 0; j < steps; j++)
            pat->seq_v[j] = fr_value(c, ((float)j + 0.5f) / (float)steps - 0.5f, nm);
        mus_roughness(fz_raw, (int)SMALL_N, steps, rough);
        mus_seq_build(pat->seq_v, rough, steps, pd(s, P_SRANGE), scale_eff(s), pd(s, P_SDENS), pat->seq_deg,
                      pat->seq_gate, pat->seq_vel);
        if (eng(si) == ENG_DRUMS) {      /* DRUMS: the SEQ window is the FRACTAL track's tone (Appendix K: the tracks
                                            have their own fractals, drum_publish) */
            float *t = fz_grv;
            for (j = 0; j < (int)SYN_EXC_N; j++)
                t[j] = fz_raw[j] - mean;
            syn_set_exc(si, t);
            drum_publish(s);
        }
    }
    return 1;
}

static void win_built(slot_t *s, int v, const fr_ctx_t *c)   /* a full build is in the cache: measure it */
{
    win_t *w = wwin(s, v);
    if (c != wctx(s, v))
        (*wctx(s, v)) = *c;
    w->nm = fr_measure(wctx(s, v), win_cache(s, v), win_n(s, v));
    w->have = (*wctx(s, v)).v;
    w->valid = 1;
    w->held = 0;
    w->fast_at = 0;
    s->vdirty[v] = 0;
    n_full += slot_of(s) == ed_slot;
}

/* The window's next step: 0 nothing to do (or not yet), 1 done by a fast path (published), 2 it needs a full build.
 * moved: want changed since the last frame (the settle time starts again). */
static int win_fast(slot_t *s, int v, int moved, uint32_t now)
{
    win_t *w = wwin(s, v);
    const fr_view_t *t = &s->want[v];
    fr_view_t g;
    float *u;
    uint32_t n = win_n(s, v), i, step;
    int32_t k = 0;
    int is2d = fr_is2d(t->func);
    if (!w->valid || s->vdirty[v])
        return 2;
    if (moved && w->fast_at)
        w->fast_at = now;
    if (!moved && w->fast_at && now - w->fast_at >= SETTLE_MS) {   /* still: measure again, at the exact view */
        if (w->held || !view_same(t, &w->have))
            return 2;
        w->fast_at = 0;
    }
    if (view_same(t, &w->have))
        return 0;
    g = *t;
    if (g.func == FR_SKETCH || (fr_is_live(g.func) && g.x != w->have.x))   /* (a drawing; a live X: no slides) */
        return 2;
    if (g.func != w->have.func || g.zoom != w->have.zoom || g.detail != w->have.detail ||
        g.morph != w->have.morph || g.morph2 != w->have.morph2 || (is2d && g.y != w->have.y))
        return 2;
    if (g.x != w->have.x) {              /* a slide: whole samples (a modulated X: snapped to them) */
        int32_t dx = (int32_t)(g.x - w->have.x);
        float kf;
        if (is2d && (*wctx(s, v)).ts != 0.0f)   /* (a tilted scanline moves in Y too) */
            return 2;
        step = x_step(&g, n);
        kf = (float)dx / (float)step;
        k = (int32_t)(kf + (kf < 0.0f ? -0.5f : 0.5f));
        if (k <= -(int32_t)n || k >= (int32_t)n)
            return 2;
        {
            int32_t r = (int32_t)(g.x - (w->have.x + (uint32_t)k * step));
            if ((r < 0 ? -r : r) > 2) {  /* not whole (2 Q32 units: the step's rounding) */
                if (!s->xmod[v])
                    return 2;
                if (!w->fast_at)
                    w->fast_at = now;
                g.x = w->have.x + (uint32_t)k * step;
            }
        }
        if (view_same(&g, &w->have))     /* less than a sample: shown at the settle */
            return 0;
    }
    if (big(s, v) && !fr_is_live(g.func) && !free_mip(slot_of(s), osc_of(v)))
        return 0;
    u = win_cache(s, v);
    if (k) {
        if (k > 0) {                     /* new[i] = old[i + k]; the last k points are new */
            for (i = 0; i + (uint32_t)k < n; i++)
                u[i] = u[i + (uint32_t)k];
            fr_prep(wctx(s, v), &g);
            fr_raw_block(wctx(s, v), u, n - (uint32_t)k, n, n);
        } else {                         /* new[i] = old[i + k]; the first -k points are new */
            for (i = n; i-- > (uint32_t)-k;)
                u[i] = u[i - (uint32_t)-k];
            fr_prep(wctx(s, v), &g);
            fr_raw_block(wctx(s, v), u, 0, (uint32_t)-k, n);
        }
        w->held = 1;                     /* (the placement stays the last full build's until the settle) */
        w->fast_at = now;
        n_slide += slot_of(s) == ed_slot;
        if (big(s, v)) {                 /* new(p) = old(p + k/n): the render glides across it (synth.h) */
            float *tg = &osc_tag[slot_of(s)][osc_of(v)];
            *tg += (float)k / (float)n;
            *tg -= f_floor(*tg);
        }
    } else {                             /* a re-finish: Y and EDGE only act in fr_finish */
        (*wctx(s, v)).v.y = g.y;
        (*wctx(s, v)).v.edge = g.edge;
        n_refin += slot_of(s) == ed_slot;
    }
    w->have = g;
    win_publish(s, v);
    return 1;
}

static void small_full(slot_t *s, int v)  /* a 256-point window, whole */
{
    fr_prep(wctx(s, v), &s->want[v]);
    fr_raw_block(wctx(s, v), win_cache(s, v), 0, SMALL_N, SMALL_N);
    win_built(s, v, wctx(s, v));
    win_publish(s, v);
}

static void job_start(int si, int v)
{
    slot_t *s = &slot[si];
    fr_prep(&job.c, &s->want[v]);
    wwin(s, v)->valid = 0;                 /* (the cache is written as it goes) */
    s->vdirty[v] = 0;
    job.slot = (uint8_t)si;
    job.view = (uint8_t)v;
    job.pos = 0;
    job.busy = 1;
    job.done = 0;
}

/* the matrix's offset on value id in slot s now: each row's source times its depth, as the render last had them */
static float mod_sum(const slot_t *s, int id)
{
    int i, si = slot_of(s);
    float t = 0.0f;
    if (!pv(s, P_MTX_ON))
        return 0.0f;
    for (i = 0; i < PRE_ROWS; i++)
        if (s->mtx[i].src != MS_OFF && s->mtx[i].src < NMS && row_id(&s->mtx[i]) == id)
            t += syn_st[si].src[s->mtx[i].src] * syn_st[si].depth[i];
    return t;
}

static int mod_routed(const slot_t *s, int id)   /* a row goes to value id (the matrix on) */
{
    int i;
    if (!pv(s, P_MTX_ON))
        return 0;
    for (i = 0; i < PRE_ROWS; i++)
        if (s->mtx[i].src != MS_OFF && row_id(&s->mtx[i]) == id)
            return 1;
    return 0;
}

/* a window's view with the matrix's offsets (section 7.4, class T), at the editing resolution of section 6.11 */
static void want_view(slot_t *s, int v)
{
    fr_view_t *w = &s->want[v];
    int f;
    float o[NWF], width;
    int nf = is_osc(v) ? FR_NFUNC : FR_NWIN;   /* (the live functions: an oscillator's only) */
    *w = s->view[v];
    s->xmod[v] = 0;
    if (!pv(s, P_MTX_ON) || w->func == FR_SKETCH)   /* (a drawing's bytes are not numbers to move) */
        return;
    for (f = 0; f < NWF; f++)
        o[f] = mod_routed(s, P_WIN(V_PW[v], f)) ? mod_sum(s, P_WIN(V_PW[v], f)) : 0.0f;
    s->xmod[v] = (uint8_t)mod_routed(s, P_WIN(V_PW[v], WF_X));
    if (o[WF_FUNC] != 0.0f) {            /* (never onto ETCHSKETCH: these bytes are no drawing) */
        w->func = (uint8_t)clampi(w->func + iround(o[WF_FUNC] * (float)(nf - 1)), 0, nf - 1);
        if (w->func == FR_SKETCH)
            w->func = s->view[v].func;
    }
    if (o[WF_EDGE] != 0.0f)
        w->edge = (uint8_t)clampi(w->edge + iround(o[WF_EDGE] * (float)(FR_NEDGE - 1)), 0, FR_NEDGE - 1);
    w->zoom = (int16_t)clampi(w->zoom + iround(o[WF_ZOOM] * 384.0f), zoom_lo(v, w->func), fr_zoom_max(w->func));
    w->detail = (uint8_t)clampi(w->detail + iround(o[WF_DETAIL] * (float)FR_DETAIL_MAX), 0, FR_DETAIL_MAX);
    w->morph = (uint16_t)clampi(w->morph + iround(o[WF_MORPH] * (float)FR_MORPH_MAX), 0, FR_MORPH_MAX);
    w->morph2 = (uint16_t)clampi(w->morph2 + iround(o[WF_MORPH2] * (float)FR_MORPH_MAX), 0, FR_MORPH_MAX);
    width = f_exp2(-(float)w->zoom / (float)FR_ZOOM_PER_OCT);
    if (o[WF_X] != 0.0f) {               /* 100 %: one window */
        float q = o[WF_X] * width;
        q -= f_floor(q + 0.5f);
        w->x += (uint32_t)(int32_t)(f_clamp(q, -0.5f, 0.49999f) * F_Q32);
    }
    if (o[WF_Y] != 0.0f) {
        if (fr_is2d(w->func))            /* 100 %: the window's width; in 1/1024 of it */
            w->y = f_clamp(w->y + (float)iround(o[WF_Y] * 1024.0f) * (4.0f / 1024.0f) * width, -2.0f, 2.0f);
        else                             /* 100 %: two window heights; in 1/256 of one */
            w->y = f_clamp(w->y + (float)iround(o[WF_Y] * 512.0f) * (1.0f / 256.0f), -8.0f, 8.0f);
    }
}

static void mod_frame(void)              /* the main loop's matrix destinations, every frame */
{
    int si, k, v;
    for (si = 0; si < NSLOTS; si++) {
        slot_t *s = &slot[si];
        int changed = 0;
        for (k = 0; k < NDISC; k++) {    /* the lists and steps */
            int id = DISC[k], e = pv(s, id);
            if (mod_routed(s, id))
                e = par_clamp(id, e + iround(mod_sum(s, id) * (float)(REG[id].hi - REG[id].lo)));
            if (e != s->disc[k]) {
                s->disc[k] = (int16_t)e;
                changed = 1;
                if (id == P_ASTEPS)
                    s->vdirty[V_ARP] = 1;
                if (id == P_SSTEPS || id == P_SRANGE || id == P_SDENS || id == P_SCALE)
                    s->vdirty[V_SEQ] = 1;
            }
        }
        if (changed)
            slot_apply(s);
        for (v = 0; v < NVIEW; v++)
            if (has_view(si, v))
                want_view(s, v);
        if (hyb(si))
            osc_live(s);
    }
}

/* returns 1 when something on the screen changed */
static int jobs_run(uint32_t budget_ms)
{
    static fr_view_t last[NSLOTS][NVIEW];   /* last frame's want: has it moved? */
    uint32_t t0 = plat_ms();
    int i, v, r, changed = 0, small_done = 0;
    int moved[NSLOTS][NVIEW];
    for (i = 0; i < NSLOTS; i++)
        for (v = 0; v < NVIEW; v++) {
            moved[i][v] = !view_same(&slot[i].want[v], &last[i][v]);
            last[i][v] = slot[i].want[v];
        }
    if (job.busy && !job.done) {         /* a newer view: start over if less than half is done (section 6.11) */
        slot_t *s = &slot[job.slot];
        if (s->vdirty[job.view] || (!view_same(&s->want[job.view], &job.c.v) && job.pos < win_n(s, job.view) / 2u))
            job.busy = 0;
    }
    for (i = 0; i < SYN_OSC * NHYB; i++) {   /* the oscillators (the edited slot's first): fast paths now; a full
                                                build, one at a time */
        int si = hyb(ed_slot) ? (ed_slot + i / SYN_OSC) % NHYB : i / SYN_OSC, ov = V_OSCN[i % SYN_OSC];
        if (job.busy && job.slot == si && job.view == ov)
            continue;
        r = win_fast(&slot[si], ov, moved[si][ov], t0);
        changed |= r == 1;
        if (r == 2 && !job.busy)
            job_start(si, ov);
    }
    while (job.busy && !job.done) {
        uint32_t end = job.pos + 32u, n = win_n(&slot[job.slot], job.view);
        fr_raw_block(&job.c, win_cache(&slot[job.slot], job.view), job.pos, end, n);
        job.pos = end;
        if (job.pos >= n) {
            win_built(&slot[job.slot], job.view, &job.c);
            job.done = 1;
            break;
        }
        if (budget_ms && plat_ms() - t0 >= budget_ms)
            break;
    }
    if (job.busy && job.done && win_publish(&slot[job.slot], job.view)) {
        job.busy = 0;
        changed = 1;
    }
    for (i = 0; i < NSLOTS; i++) {       /* the small windows: fast paths, and full builds while there is time */
        int si = (ed_slot + i) % NSLOTS;
        for (v = 0; v < NVIEW; v++) {    /* (LFO1 .. SEQ) */
            if (big(&slot[si], v) || !has_view(si, v))
                continue;
            r = win_fast(&slot[si], v, moved[si][v], t0);
            if (r == 2 && (!small_done || !budget_ms || plat_ms() - t0 < budget_ms)) {
                small_full(&slot[si], v);
                small_done = 1;
                r = 1;
            }
            changed |= r == 1;
        }
    }
    return changed;
}

static int jobs_pending(void)
{
    int si, v;
    if (job.busy)
        return 1;
    for (si = 0; si < NSLOTS; si++)
        for (v = 0; v < NVIEW; v++)
            if (has_view(si, v) && (slot[si].vdirty[v] || !wwin(&slot[si], v)->valid))
                return 1;
    return 0;
}
