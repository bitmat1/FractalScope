/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: the host harness's side (PLAT_HOST only): app_expect, the checks its tests use.
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
#ifdef PLAT_HOST
static int name_is(const char *a, const char *b) { return t_eq(a, b); }
static uint32_t mark_slide, mark_refin, mark_full;

int app_expect(const char *what, int *got)
{
    if (!strncmp(what, "scset_", 6))     /* (Appendix S) scset_K: GLO6 SCOPE's setting K (CHANNELS .. GAIN) */
        *got = sc_set[atoi(what + 6) & 3];
    else if (!strcmp(what, "page"))
        *got = fu.page;
    else if (!strcmp(what, "mute"))      /* (v3) the slots MUTEd and SOLOed: bit n slot n + 1 */
        *got = mute_mask;
    else if (!strcmp(what, "solo"))
        *got = solo_mask;
    else if (!strncmp(what, "fxo_", 4))  /* (v3) fxo_K: the edited slot's chain place K's effect as the render has it */
        *got = syn_par[ed_slot].fx_order[atoi(what + 4) & 3];
    else if (!strncmp(what, "slvl_", 5)) /* (v3) slvl_S: slot S's gain to the render, % */
        *got = iround(syn_par[atoi(what + 5) & 3].level * 100.0f);
    else if (!strncmp(what, "macro_", 6))   /* (v3) macro_K: MODK to the render, % */
        *got = iround(syn_par[ed_slot].macro[atoi(what + 6) & 3] * 100.0f);
    else if (!strcmp(what, "fxsel"))
        *got = fu.fxsel;
    else if (!strcmp(what, "up1")) {     /* (v3.1) a version-1 preset converted: FILTER on; DIST on, COMP off, (empty),
                                            DELAY on; SEND 30. RVON x 10000 + its four places, a digit each */
        static preset_t q;
        int k;
        pre_init_eng(&q, ENG_FRACTAL);
        q.val[P_FLT_ON] = 1;
        q.val[P_FX1] = FX_DIST, q.val[P_FX1 + 1] = FX_COMP, q.val[P_FX1 + 2] = FX_NONE, q.val[P_FX1 + 3] = FX_DELAY;
        q.val[P_XON] = 1, q.val[P_KON] = 0, q.val[P_DLY_ON] = 1, q.val[P_RVSEND] = 30;
        q.version = 1u;
        q.crc = pre_crc(&q);
        pre_upgrade(&q);
        *got = pre_ok(&q) ? q.val[P_RVON] * 10000 : -1;
        for (k = 0; k < 4 && *got >= 0; k++)
            *got += q.val[P_FX1 + k] * (k == 0 ? 1000 : k == 1 ? 100 : k == 2 ? 10 : 1);
    }
    else if (!strncmp(what, "ctl_", 4))  /* (v3.1) ctl_K: the shown page's control K (a registry ID, or a C_ code) */
        *got = pgp(fu.page)->ctl[atoi(what + 4) & 3];
    else if (!strcmp(what, "dirty"))
        *got = ES->dirty;
    else if (!strcmp(what, "sx_taken"))  /* (Appendix P) SysEx dumps taken; the last ACK's status; a bulk going out,
                                            its presets sent */
        *got = frx_taken;
    else if (!strcmp(what, "sx_err"))
        *got = frx_err;
    else if (!strcmp(what, "sx_tx"))
        *got = frx_tx.on;
    else if (!strcmp(what, "sx_count"))
        *got = frx_tx.count;
    else if (!strncmp(what, "sxv_", 4) && strchr(what + 4, '_'))   /* sxv_S_ID: slot S's value ID */
        *got = pv(&slot[atoi(what + 4) % NSLOTS], atoi(strchr(what + 4, '_') + 1) % NPARAM);
    else if (!strncmp(what, "sxdirty_", 8))   /* sxdirty_S: slot S has edits */
        *got = slot[atoi(what + 8) % NSLOTS].dirty;
    else if (!strncmp(what, "sxrow_", 6) && strchr(what + 6, '_'))   /* sxrow_S_R: slot S's row R: source x 1000 +
                                                                       depth + 100 */
    {
        const pre_row_t *r = &slot[atoi(what + 6) % NSLOTS].mtx[atoi(strchr(what + 6, '_') + 1) % PRE_ROWS];
        *got = r->src * 1000 + r->depth + 100;
    }
    else if (!strncmp(what, "sxname_", 7))   /* sxname_S: slot S's name's first letter */
        *got = (unsigned char)slot[atoi(what + 7) % NSLOTS].name[0];
    else if (!strncmp(what, "sxfunc_", 7) && strchr(what + 7, '_'))   /* sxfunc_S_V: slot S's window V's function */
        *got = slot[atoi(what + 7) % NSLOTS].view[atoi(strchr(what + 7, '_') + 1) % NVIEW].func;
    else if (!strncmp(what, "vu_", 3))   /* (Appendix O) vu_N: slot N's meter on GLO2, dB (-48: silent) */
        *got = iround(vu_db[atoi(what + 3) % NSLOTS]);
    else if (!strncmp(what, "vupk_", 5))   /* vupk_N: its peak held, dB */
        *got = iround(vu_pk[atoi(what + 5) % NSLOTS]);
    else if (!strncmp(what, "lfo_on_", 7))   /* (Appendix N.7) lfo_on_K: LFO1 (0), LFO2 (1) or LFO3 (2) runs */
        *got = syn_par[ed_slot].lfo_on[atoi(what + 7) % SYN_NLFO];
    else if (!strcmp(what, "saver"))     /* (Appendix M) the screensaver is on; the notes it has played */
        *got = sv.on;
    else if (!strcmp(what, "saver_notes"))
        *got = (int)sv.notes;
    else if (!strcmp(what, "saver_mute"))   /* (M.7) muted; the output's gain now, % */
        *got = sv_mute;
    else if (!strcmp(what, "out_gain"))
        *got = iround(sv_gain * 100.0f);
    else if (!strcmp(what, "ext_bpm"))   /* the followed tempo (0: none), its Start */
        *got = (int)(syn_ext.bpm + 0.5f);
    else if (!strcmp(what, "ext_run"))
        *got = syn_ext.running;
    else if (!strncmp(what, "wheel_", 6) && atoi(what + 6) < NSLOTS)   /* wheel_N: slot N's WHEEL source, 0..127 */
        *got = iround(syn_st[atoi(what + 6)].src[SM_WHEEL] * 127.0f);
    else if (!strncmp(what, "oct_", 4) && atoi(what + 4) < NSLOTS)   /* oct_N: slot N's OCTAVE */
        *got = pv(&slot[atoi(what + 4)], P_OCT);
    else if (!strcmp(what, "voices"))
        *got = (int)syn_info.voices_on;
    else if (!strcmp(what, "seq"))
        *got = syn_st[ed_slot].seq_playing;
    else if (!strncmp(what, "seq_", 4) && what[4] >= '0' && what[4] <= '9' && atoi(what + 4) < NSLOTS)   /* seq_N: slot N's sequence plays (Appendix H) */
        *got = syn_st[atoi(what + 4)].seq_playing;
    else if (!strncmp(what, "sstep_", 6) && atoi(what + 6) < NSLOTS) /* sstep_N: slot N's SEQ step */
        *got = syn_st[atoi(what + 6)].seq_step;
    else if (!strncmp(what, "astep_", 6) && atoi(what + 6) < NSLOTS) /* astep_N: slot N's ARP step (-1: stopped) */
        *got = syn_st[atoi(what + 6)].arp_step;
    else if (!strncmp(what, "snotes_", 7) && atoi(what + 7) < NSLOTS) {   /* snotes_N: notes slot N sounds */
        int i, n = 0;
        for (i = 0; i < 128; i++)
            n += (int)(syn_st[atoi(what + 7)].notes[i >> 5] >> (i & 31) & 1u);
        *got = n;
    } else if (!strncmp(what, "slev_", 5) && atoi(what + 5) < NSLOTS)   /* slev_N: slot N's LEVEL (GLO2) */
        *got = pv(&slot[atoi(what + 5)], P_LEVEL);
    else if (!strcmp(what, "speaker"))   /* the output as the audio has it (synth.h SPK_*) */
        *got = (int)syn_speaker;
    else if (!strcmp(what, "func"))
        *got = ES->view[V_OSC].func;
    else if (!strcmp(what, "intro"))     /* the start's animation has the screen */
        *got = intro_on;
    else if (!strncmp(what, "kctl_", 5)) {   /* (Appendix V) kctl_K: the value knob K+1 edits on the page now (its
                                                registry ID; < 0 a control, -1 none), kctl_K = 1000 + ID when named Y */
        int c = page_ctl(atoi(what + 5) & 3);
        *got = c >= 0 ? ctl_param(c) : c;
        if (c >= 0 && !strcmp(ctl_name(atoi(what + 5) & 3), "Y"))
            *got += 1000;
    } else if (!strcmp(what, "introhand")) /* ... and a knob has taken its zoom over (Appendix K) */
        *got = intro_on && intro_hand;
    else if (!strcmp(what, "introzoom")) /* ... the zoom, tenths of an octave */
        *got = (int)(intro_oct * 10.0f + 0.5f);
    else if (!strcmp(what, "lfofunc"))   /* LFO1's window's function (Appendix J: CHAOS may be one) */
        *got = ES->view[V_LFO].func;
    else if (!strcmp(what, "lfocha"))    /* the synth runs LFO1 as an attractor */
        *got = (int)syn_par[ed_slot].lfo_cha[0];
    else if (!strncmp(what, "lfocha_", 7))   /* (Appendix O) lfocha_K: the synth runs LFO K+1 as an attractor */
        *got = (int)syn_par[ed_slot].lfo_cha[atoi(what + 7) % SYN_NLFO];
    else if (!strncmp(what, "vxq_", 4))  /* vxq_V: window V's X, in 1024ths of the period */
        *got = (int)(ES->view[atoi(what + 4) % NVIEW].x >> 22);
    else if (!strncmp(what, "vy_", 3))   /* vy_V: window V's Y, x100 */
        *got = iround(ES->view[atoi(what + 3) % NVIEW].y * 100.0f);
    else if (!strcmp(what, "lfov"))      /* LFO1's value now, x100 */
        *got = (int)(syn_st[ed_slot].lfo_val[0] * 100.0f + (syn_st[ed_slot].lfo_val[0] < 0.0f ? -0.5f : 0.5f));
    else if (!strcmp(what, "zoom"))
        *got = ES->view[V_OSC].zoom;
    else if (!strcmp(what, "registry"))
        *got = par_registry_ok();
    else if (!strcmp(what, "nslots"))
        *got = NSLOTS;
    else if (!strcmp(what, "slot"))
        *got = ed_slot;
    else if (!strcmp(what, "edit_view"))
        *got = fu.edit_view;
    else if (!strcmp(what, "armed"))
        *got = fu.rec_armed;
    else if (!strncmp(what, "rec_", 4) && what[4] >= '0' && what[4] <= '9')   /* rec_I: step I's note (0 GEN, 1 REST) */
        *got = ES->rec[atoi(what + 4) % PRE_STEPS].note;
    else if (!strcmp(what, "rec_cur"))
        *got = fu.rec_cur;
    else if (!strcmp(what, "rec_n"))     /* steps recorded (not GEN) */
        for (int i = *got = 0; i < PRE_STEPS; i++)
            *got += ES->rec[i].note != REC_GEN;
    else if (!strcmp(what, "engine"))    /* the edited slot's engine (ENG_*) */
        *got = eng(ed_slot);
    else if (!strcmp(what, "n_pre"))     /* its engine's presets */
        *got = NPRESETS;
    else if (!strcmp(what, "slot_bytes"))   /* a slot's working copy and windows in RAM */
        *got = (int)sizeof(slot_t);
    else if (!strcmp(what, "rec_ties"))  /* SUSTAIN steps */
        for (int i = *got = 0; i < PRE_STEPS; i++)
            *got += ES->rec[i].note == REC_TIE;
    else if (!strcmp(what, "seq_held10"))   /* the SEQ note last started: its gate in tenths of a step */
        *got = (int)(syn_st[ed_slot].seq_held * 10.0f + 0.5f);
    else if (!strcmp(what, "seq_step"))
        *got = syn_st[ed_slot].seq_step;
    else if (!strcmp(what, "arp_held"))
        *got = syn_st[ed_slot].arp_held;
    else if (!strcmp(what, "scope_trig"))   /* the last trace stood on a note's period */
        *got = fu.scope_trig;
    else if (!strcmp(what, "keylock_shown"))   /* (Appendix S) the header shows the key (KEY LOCK on, not DRUMS) */
        *got = eng(ed_slot) != ENG_DRUMS && pv(ES, P_KLOCK);
    else if (!strcmp(what, "scope_diff"))   /* its movement since the frame before, tenths of a row */
        *got = fu.scope_diff;
    else if (!strcmp(what, "scope_pk"))     /* its scale: the recent peak, thousandths of full scale */
        *got = (int)(fu.scope_pk * 1000.0f);
    else if (!strcmp(what, "theme"))
        *got = slot_col[ed_slot][0];
    else if (!strcmp(what, "themes_differ")) {   /* the four slots' colours all differ */
        int a, b;
        for (*got = 1, a = 0; a < NSLOTS; a++)
            for (b = a + 1; b < NSLOTS; b++)
                if (slot_col[a][0] == slot_col[b][0] && slot_col[a][1] == slot_col[b][1])
                    *got = 0;
    }
    else if (!strcmp(what, "name_v1"))
        *got = t_eq(ES->name, "V1 SOUND");
    else if (!strcmp(what, "preset"))    /* the edited slot's preset number */
        *got = ES->preset;
    else if (!strncmp(what, "sq", 2) && strchr(what, '_')) {   /* (Appendix T.2) sqX_S[_Q]: slot S's sequences */
        const char *a = strchr(what, '_') + 1, *b = strchr(a, '_');
        int sl = atoi(a) % NSLOTS, q = b ? atoi(b + 1) % (NPRESETS + SQ_N) : 0;
        sq_rec_t r;
        if (!strncmp(what, "sqcur_", 6))     /* the sequence the working copy has (SQ_*: 0 OWN, 1.. P, 33.. S) */
            *got = sq_cur[sl];
        else if (!strncmp(what, "sqok_", 5)) /* place Q (0..31 P, 32..47 S) holds a sequence */
            *got = sq_read(sl, q, &r);
        else if (!strncmp(what, "sqsteps_", 8))   /* place Q's STEPS (0: empty) */
            *got = sq_read(sl, q, &r) ? r.v[0] : 0;
        else if (!strncmp(what, "sqrec_", 6))     /* place Q's first recorded step's note */
            *got = sq_read(sl, q, &r) ? r.rec[0].note : -1;
        else
            return 0;
    }
    else if (!strncmp(what, "slsteps_", 8))  /* slot S's working copy's STEPS, first step's note, SEQ window's func */
        *got = pv(&slot[atoi(what + 8) % NSLOTS], P_SSTEPS);
    else if (!strncmp(what, "slrec_", 6))
        *got = slot[atoi(what + 6) % NSLOTS].rec[0].note;
    else if (!strncmp(what, "slssrc_", 7))
        *got = pv(&slot[atoi(what + 7) % NSLOTS], P_SSRC);
    else if (!strncmp(what, "song", 4) && strchr(what, '_')) {   /* (Appendix T) songX_S[_K]: slot S's song */
        const char *a = strchr(what, '_') + 1, *b = strchr(a, '_');
        int sl = atoi(a) % NSLOTS, k = b ? atoi(b + 1) % SONG_N : 0;
        if (!strncmp(what, "songent_", 8))   /* the entry playing (-1: not following) */
            *got = sg[sl].run ? sg[sl].ent : -1;
        else if (!strncmp(what, "songlen_", 8))
            *got = song_len(sl);
        else if (!strncmp(what, "songtotal_", 10))   /* (T.3) the header's TOTAL */
            *got = song_bars(sl);
        else if (!strncmp(what, "songon_", 7))
            *got = song_on[sl];
        else if (!strncmp(what, "songpre_", 8))   /* songpre_S_K: entry K's pre (0 END, 1 REST, 2 + preset - 1) */
            *got = song[sl][k].pre;
        else if (!strncmp(what, "songbars_", 9))
            *got = song[sl][k].bars;
        else if (!strncmp(what, "songseq_", 8))  /* songseq_S_K: entry K's sequence as stored (SQ_*) */
            *got = song_seq[sl][k];
        else if (!strncmp(what, "songtk_", 7))   /* the render's ticks since step 1 */
            *got = syn_st[sl].song_tk;
        else if (!strncmp(what, "songsil_", 8))  /* the sequence steps silently (a REST) */
            *got = !syn_par[sl].seq_on;
        else if (!strncmp(what, "songpreset_", 11))   /* the slot's preset */
            *got = slot[sl].preset;
        else
            return 0;
    }
    else if (!strcmp(what, "batfill"))   /* the battery gauge's fill in pixels (-1: not read yet) */
        *got = bat_fill(plat_ms());
    else if (!strcmp(what, "batlow"))    /* the gauge is red */
        *got = bat_low;
    else if (!strcmp(what, "slsrc"))     /* (T.3) SEQ COPY TO LIBRARY's SOURCE place (0..47) */
        *got = fu.sl_place;
    else if (!strcmp(what, "pending"))   /* PRESET turned, not loaded yet: the target (0: none) */
        *got = fu.pre_pending ? fu.pre_target : 0;
    else if (!strcmp(what, "banks_made"))
        *got = banks_made;
    else if (!strcmp(what, "name_init"))
        *got = name_is(ES->name, "INIT");
    else if (!strcmp(what, "dseq_bad")) {   /* (Appendix S) of 200 draws of the DRUMS slot's sequence, those whose KICK
                                               misses a step of 1 and 3 or whose SNARE misses the backbeat, or where
                                               no other track plays; the slot as it was after */
        int k, bad = 0, n = drum_steps(ES), i, tr;
        preset_t keep;
        slot_to_pre(ES, &keep);
        for (k = 0; k < 200; k++) {
            int others = 0;
            fu.drnd_at = 0;
            drum_seq_random();
            for (i = 0; i < n; i += 8)
                bad += !syn_drum[0][i] || !syn_drum[1][(i + 4) % n];
            for (tr = 2; tr < SYN_TRACKS; tr++)
                for (i = 0; i < n; i++)
                    others += syn_drum[tr][i] != 0;
            bad += !others;
        }
        pre_to_slot(&keep, ES);
        slot_loaded(ed_slot);
        *got = bad;
    }
    else if (!strcmp(what, "fac_bad")) {   /* (Appendix R) the recipes' tokens that don't read, all 96 made */
        int g, n;
        fac_bad = 0;
        for (g = 0; g < 3; g++)
            for (n = 0; n < NPRESETS; n++)
                fac_named(&pre_tmp, g, n);
        *got = fac_bad;
    }
    else if (!strcmp(what, "rnd_steps_bad")) {   /* (Appendix R) of 1000 random draws, ARP or SEQ STEPS not 4, 8,
                                                     16 or 32 */
        uint32_t r = 12345u;
        int i, a, q;
        *got = 0;
        for (i = 0; i < 1000; i++) {
            pre_init_eng(&pre_tmp, ENG_FRACTAL);
            pre_randomize(&pre_tmp, &r, 0, i % 101);
            a = pre_tmp.val[P_ASTEPS];
            q = pre_tmp.val[P_SSTEPS];
            *got += !(a == 4 || a == 8 || a == 16 || a == 32) || !(q == 4 || q == 8 || q == 16 || q == 32);
        }
    }
    else if (!strcmp(what, "name_fac1")) {   /* the name is slot 1's first factory preset's */
        slot_factory(&pre_tmp, 0, 0, 0);
        *got = name_is(ES->name, pre_tmp.name);
    }
    else if (!strcmp(what, "name_len"))
        for (*got = 0; ES->name[*got]; ++*got)
            ;
    else if (!strncmp(what, "name_", 5) && what[5] >= '0' && what[5] <= '9')   /* name_I: the name's letter I */
        *got = atoi(what + 5) < PRE_NAME ? (int)(unsigned char)ES->name[atoi(what + 5)] : -1;
    else if (!strncmp(what, "pname_", 6))    /* pname_N: preset N's name table entry, its first letter */
        *got = (int)(unsigned char)pre_names[(atoi(what + 6) - 1) % NALLPRE][0];
    else if (!strcmp(what, "sv_slot"))
        *got = fu.sv_slot;
    else if (!strcmp(what, "sv_cur"))
        *got = fu.sv_cur;
    else if (!strcmp(what, "undo"))      /* RANDOMIZE can be undone */
        *got = fu.rnd_at != 0;
    else if (!strcmp(what, "random_ok")) {   /* every value with a random range inside it */
        int i;
        *got = 1;
        for (i = 0; i < NPARAM; i++)
            if (REG[i].scope == SC_PRESET && REG[i].rlo <= REG[i].rhi &&
                (ES->val[i] < REG[i].rlo || ES->val[i] > REG[i].rhi))
                *got = 0;
    } else if (!strcmp(what, "rows"))      /* matrix rows in use */
    {
        int i;
        *got = 0;
        for (i = 0; i < PRE_ROWS; i++)
            *got += ES->mtx[i].src != MS_OFF;
    }
    else if (!strcmp(what, "cpu_meter"))  /* the meter has run: a peak was published */
        *got = cpu_peak > 0.0f;
    else if (!strncmp(what, "blk_", 4)) {   /* (Appendix W) the last block's counts (synth.h syn_blk_t) */
        const char *k = what + 4;
        *got = !strcmp(k, "voices") ? syn_blk.voices : !strcmp(k, "notes") ? syn_blk.notes : !strcmp(k, "tab") ? syn_blk.tab
             : !strcmp(k, "fade") ? syn_blk.fade : !strcmp(k, "slow") ? syn_blk.slow : !strcmp(k, "str") ? syn_blk.str
             : !strcmp(k, "cha") ? syn_blk.cha : !strcmp(k, "drum") ? syn_blk.drum : !strcmp(k, "slots") ? syn_blk.slots
             : !strcmp(k, "rev") ? syn_blk.rev : -1;
    } else if (!strcmp(what, "worst_seen"))   /* a worst block recorded since the start (and this second's) */
        *got = worst_ever.load > 0.0f && worst_sec_last.load > 0.0f;
    else if (!strcmp(what, "worst_secs"))    /* whole seconds the 1-second record has moved on */
        *got = (int)worst_sec_n;
    else if (!strcmp(what, "perf_on"))       /* PERF reports streaming */
        *got = frx_perf.on;
    else if (!strcmp(what, "prof_parts")) {  /* the last second's parts that took any time */
        int k;
        *got = 0;
        for (k = 0; k < PR_N; k++)
            *got += prof_last.avg[k] > 0.0f;
    } else if (!strcmp(what, "stage_blocks")) {   /* the last second's blocks, counted by stage */
        int k;
        *got = 0;
        for (k = 0; k < ML_N; k++)
            *got += prof_last.st_n[k];
    }
    else if (!strcmp(what, "morph"))     /* the oscillator's window */
        *got = ES->view[V_OSC].morph;
    else if (!strcmp(what, "morph2"))
        *got = ES->view[V_OSC].morph2;
    else if (!strcmp(what, "detail"))
        *got = ES->view[V_OSC].detail;
    else if (!strcmp(what, "edge"))
        *got = ES->view[V_OSC].edge;
    else if (!strcmp(what, "xstep"))     /* X's place in table samples from 0 */
        *got = (int)((int32_t)ES->view[V_OSC].x / (int32_t)x_step(&ES->view[V_OSC], SYN_TABLE));
    else if (!strcmp(what, "lfo2_func"))
        *got = ES->view[V_LFO2].func;
    else if (!strcmp(what, "mrow"))
        *got = fu.mrow;
    else if (!strcmp(what, "row_src"))   /* the MATRIX page's row */
        *got = ES->mtx[fu.mrow].src;
    else if (!strcmp(what, "row_dst"))
        *got = row_id(&ES->mtx[fu.mrow]);
    else if (!strcmp(what, "row_depth"))
        *got = ES->mtx[fu.mrow].depth;
    else if (!strcmp(what, "mtop"))      /* (Appendix N) the first row the MATRIX page shows */
        *got = fu.mtop;
    else if (!strncmp(what, "rsrc_", 5)) /* rsrc_N, rdst_N, rdep_N: row N's (from 0) source, destination, depth */
        *got = ES->mtx[atoi(what + 5) % PRE_ROWS].src;
    else if (!strncmp(what, "rdst_", 5))
        *got = row_id(&ES->mtx[atoi(what + 5) % PRE_ROWS]);
    else if (!strncmp(what, "rdep_", 5))
        *got = ES->mtx[atoi(what + 5) % PRE_ROWS].depth;
    else if (!strncmp(what, "srcv_", 5)) /* srcv_N: the matrix's source N now (the edited slot's), x100 */
        *got = iround(syn_st[ed_slot].src[atoi(what + 5) % SYN_NSRC] * 100.0f);
    else if (!strncmp(what, "ex_on_", 6))   /* ex_on_N: ENV3 (0) is worked out (ENV4, 1: gone, always 0) */
        *got = atoi(what + 6) < SYN_EX ? syn_par[ed_slot].ex_on[atoi(what + 6)] : 0;
    else if (!strcmp(what, "row_md"))    /* ... as compiled for the render */
        *got = syn_par[ed_slot].row[fu.mrow].dst;
    else if (!strncmp(what, "eff_", 4))  /* eff_N: value N as the matrix moves it now (the main loop's lists) */
        *got = pd(ES, atoi(what + 4));
    else if (!strcmp(what, "dly_ms"))    /* the delay time the engine has */
        *got = (int)(syn_par[ed_slot].dly_time * 1000.0f + 0.5f);
    else if (!strcmp(what, "ftype"))
        *got = syn_par[ed_slot].ftype;
    else if (!strcmp(what, "level"))     /* LEVEL as the engine has it, x100 */
        *got = (int)(syn_par[ed_slot].level * 100.0f + 0.5f);
    else if (!strcmp(what, "glide_ms"))
        *got = (int)(syn_par[ed_slot].glide * 1000.0f + 0.5f);
    else if (!strcmp(what, "lfo_phase2"))   /* LFO2's start phase in degrees */
        *got = (int)(syn_par[ed_slot].lfo_phase[1] * 360.0f + 0.5f);
    else if (!strcmp(what, "press"))
        *got = fu.press;
    else if (!strcmp(what, "mark")) {    /* (counts from here: n_slide, n_refin, n_full) */
        mark_slide = n_slide;
        mark_refin = n_refin;
        mark_full = n_full;
        *got = 0;
    } else if (!strcmp(what, "n_slide"))   /* the window paths taken since the mark */
        *got = (int)(n_slide - mark_slide);
    else if (!strcmp(what, "n_refin"))
        *got = (int)(n_refin - mark_refin);
    else if (!strcmp(what, "n_full"))
        *got = (int)(n_full - mark_full);
    else if (!strncmp(what, "rdepth_", 7))   /* row N's depth now, as the render has it (%) */
        *got = iround(syn_st[ed_slot].depth[atoi(what + 7) & 7] * 100.0f);
    else if (!strncmp(what, "dsti_", 5))     /* dsti_N: registry value N's place in the destinations */
        *got = dst_index(atoi(what + 5));
    else if (!strcmp(what, "dst_index"))     /* the MATRIX row's destination's place in the list */
        *got = dst_index(row_id(&ES->mtx[fu.mrow]));
    else if (!strncmp(what, "dst_at_", 7))   /* dst_at_N: the destination list's entry N (a registry value) */
        *got = atoi(what + 7) < n_dst ? dst_list[atoi(what + 7)] : -1;
    else if (!strcmp(what, "n_dst"))
        *got = n_dst;
    else if (!strcmp(what, "held"))      /* the oscillator's placement is held (a slide moved it) */
        *got = wwin(ES, V_OSC)->held;
    else if (!strcmp(what, "osc_busy"))  /* a full build of the oscillator is running */
        *got = job.busy;
    else if (!strcmp(what, "osc_have_x"))   /* the built window's X, in table samples from 0 */
        *got = (int)((int32_t)wwin(ES, V_OSC)->have.x / (int32_t)x_step(&wwin(ES, V_OSC)->have, SYN_TABLE));
    else if (!strcmp(what, "func2"))     /* the second oscillator's function */
        *got = ES->view[V_OSC2].func;
    else if (!strcmp(what, "osc2_noise"))   /* the render's NOISE segments for OSC2 (0: not NOISE) */
        *got = (int)syn_par[ed_slot].osc[1].noise;
    else if (!strcmp(what, "osc_mix"))   /* OSC2's share as the engine has it, x100 */
        *got = (int)(syn_par[ed_slot].osc[1].level * 100.0f + 0.5f);
    else if (!strcmp(what, "remake"))    /* asking to remake presets 1..32 */
        *got = fu.remake;
    else if (!strcmp(what, "rndall"))    /* (Appendix N.5) asking to randomize every preset */
        *got = fu.rndall;
    else if (!strcmp(what, "rnd_changed"))   /* ... presets whose values it changed, and whose names it kept */
        *got = rnd_changed;
    else if (!strcmp(what, "rnd_named"))
        *got = rnd_named;
    else if (!strncmp(what, "vzoom_", 6))   /* vzoom_V: window V's ZOOM */
        *got = ES->view[atoi(what + 6) % NVIEW].zoom;
    else if (!strcmp(what, "pview"))     /* the window the page shows (-1: none) */
        *got = page_view(fu.page);
    else if (!strncmp(what, "lfo_mhz_", 8))   /* (Appendix N) lfo_mhz_N: the edited slot's LFO N+1's rate, mHz */
        *got = iround(syn_par[ed_slot].lfo_hz[atoi(what + 8) % SYN_NLFO] * 1000.0f);
    else if (!strcmp(what, "dpage"))     /* (Appendix N) DRUMS: the white keys' first step, 0 or 16 */
        *got = drum_page();
    else if (!strcmp(what, "dtrack"))    /* DRUMS: the edited track */
        *got = fu.dtrack;
    else if (!strncmp(what, "drum_", 5)) {   /* drum_T_S: track T's step S as it plays (0 off, 1 hit, 2 accent) */
        const char *u = strchr(what + 5, '_');
        *got = syn_drum[atoi(what + 5) & 7][u ? atoi(u + 1) % SYN_MAX_STEPS : 0];
    } else if (!strncmp(what, "dpat_", 5)) {   /* dpat_T_S: track T's stored step S */
        const char *u = strchr(what + 5, '_');
        *got = drum_get(ES, atoi(what + 5) & 7, u ? atoi(u + 1) % SYN_MAX_STEPS : 0);
    } else if (!strncmp(what, "dcount_", 7)) {   /* dcount_T: track T's steps that play (of STEPS) */
        int i, tr = atoi(what + 7) & 7;
        for (*got = 0, i = 0; i < drum_steps(ES); i++)
            *got += syn_drum[tr][i] != 0;
    } else if (!strncmp(what, "dfunc_", 6))   /* dfunc_T: track T's FUNCTION */
        *got = pv(ES, P_DFUNC0 + (atoi(what + 6) & 7));
    else if (!strncmp(what, "dhits_", 6))   /* dhits_T: track T's hits since boot */
        *got = (int)syn_dst.hits[atoi(what + 6) & 7];
    else if (!strncmp(what, "dlvl_", 5))   /* dlvl_T: track T's level now, x100 */
        *got = iround(syn_dst.lvl[atoi(what + 5) & 7] * 100.0f);
    else if (!strncmp(what, "vfunc_", 6))   /* vfunc_V: window V's FUNCTION (V_*: 1 LFO1, 3 ARP ..) */
        *got = ES->view[atoi(what + 6) % NVIEW].func;
    else if (!strncmp(what, "ofunc_", 6))   /* ofunc_N: oscillator N's FUNCTION */
        *got = ES->view[V_OSCN[(unsigned)(atoi(what + 6) - 1) % SYN_OSC]].func;
    else if (!strncmp(what, "okind_", 6))   /* okind_N: oscillator N's kind in the engine (OK_*) */
        *got = syn_par[ed_slot].osc[(atoi(what + 6) - 1) & 3].kind;
    else if (!strncmp(what, "sk_", 3)) {   /* sk_I: the edited window's sketch point I (0..15) */
        int v = page_view(fu.page);
        *got = v >= 0 ? fr_sk_get(&ES->view[v], atoi(what + 3) % FR_SK_N) : -1;
    } else if (!strcmp(what, "osel")) {  /* MIX2: the oscillator it edits, 1..4 */
        *got = fu.osel + 1;
    } else if (!strcmp(what, "names_max")) {   /* the longest name in the name table */
        int n, i;
        for (*got = 0, n = 0; n < NPRESETS; n++) {
            for (i = 0; i < PRE_NAME && pre_names[n][i]; i++)
                ;
            *got = i > *got ? i : *got;
        }
    } else if (!strcmp(what, "rows_max")) {   /* the most matrix rows in a factory preset (presets 1..32) */
        int n, i, r;
        for (*got = 0, n = 0; n < PRE_FACTORY; n++) {
            bank_read(0, n / PRE_PER_BANK);
            for (r = 0, i = 0; i < PRE_ROWS; i++)
                r += (BK->p[n % PRE_PER_BANK].mtx[i].b[0] & 31u) != MS_OFF;
            *got = r > *got ? r : *got;
        }
    } else if (what[0] == 'p' && what[1] >= '0' && what[1] <= '9' && atoi(what + 1) < NPARAM)
        *got = pv(ES, atoi(what + 1));   /* pN: registry value N of the edited slot (or the global) */
    else
        return 0;
    return 1;
}

void app_host_intro(void) { intro_start(); }   /* the host's "intro": the start's animation, now */

#endif
