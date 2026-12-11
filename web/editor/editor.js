/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope's web editor and librarian (docs/PLAN-V2.md Appendix P). The editor shows every value of a slot's sound at
 * once, grouped as the FM-1's pages are; with LIVE on, each change goes to the FM-1 as you make it (SET, VIEW, ROW,
 * NAME, STEPS), and with FOLLOW on it reads the slot back every 1.5 s, so knobs turned on the FM-1 show here. The
 * librarian holds all 128 presets: from the FM-1 (BULK) or .syx files, rearranged, saved, and sent back (DUMP). */
(function () {
  "use strict";
  const F = window.Fractal, D = F.D, M = F.M;
  const $ = (id) => document.getElementById(id);
  const el = (tag, props, ...kids) => {
    const e = document.createElement(tag);
    if (props) for (const k in props) {
      if (k === "class") e.className = props[k];
      else if (k.startsWith("on")) e.addEventListener(k.slice(2), props[k]);
      else if (k in e) e[k] = props[k];
      else e.setAttribute(k, props[k]);
    }
    for (const k of kids) if (k != null) e.append(k);
    return e;
  };
  const NOTE = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"];
  const noteName = (n) => NOTE[n % 12] + (Math.floor(n / 12) - 1);

  /* ------------------------------------------------------------------ state */
  const st = {
    midi: null, inp: null, out: null, connected: false,
    slot: 0,
    work: [0, 1, 2, 3].map((s) => F.Preset.init(D.slotEngine[s])),   /* each slot's sound, as last read or edited */
    info: null, globals: {},
    lastEdit: 0, busy: false, busyAt: 0,     /* busy: a bulk going or coming (busyAt: its last frame) */
    lastEd: -1,                              /* the FM-1's edited slot as last seen (FOLLOW: the editor goes with it) */
    lib: [0, 1, 2, 3].map(() => Array.from({length: D.npresets}, () => ({p: null, name: "", chg: false}))),
    sel: null,
  };
  for (const r of D.params) if (r.sc === 1) st.globals[r.id] = r.def;
  const engIdx = (s) => F.engineIndex(D.slotEngine[s]);
  const cur = () => st.work[st.slot];

  /* ------------------------------------------------------------------ MIDI */
  const asm = F.Assembler();
  let waiters = [];                         /* {test, resolve, timer}: an answer awaited (ACK, a dump) */
  function send(f) {
    if (!st.out) return false;
    try { st.out.send(f); return true; } catch (e) { status("send failed: " + e.message, "err"); return false; }
  }
  function live(f) { st.lastEdit = Date.now(); if ($("live").checked) send(f); }
  function await_(test, ms) {
    return new Promise((resolve) => {
      const w = {test, resolve, timer: setTimeout(() => { waiters = waiters.filter((x) => x !== w); resolve(null); }, ms)};
      waiters.push(w);
    });
  }
  function status(t, cls) { const s = $("status"); s.textContent = t; s.className = "status " + (cls || ""); }

  async function connect() {
    if (!navigator.requestMIDIAccess) { status("this browser has no Web MIDI: use Chrome or Edge", "err"); return; }
    try { st.midi = await navigator.requestMIDIAccess({sysex: true}); } catch (e) {
      status("MIDI with SysEx not allowed: " + e.message, "err");
      return;
    }
    st.midi.onstatechange = listPorts;
    listPorts();
  }
  function listPorts() {
    const sel = $("ports"), was = sel.value;
    sel.innerHTML = "";
    const outs = [...st.midi.outputs.values()];
    for (const o of outs) sel.append(el("option", {value: o.id, textContent: o.name}));
    const pick = outs.find((o) => o.id === was) || outs.find((o) => /fractal|fm-?1/i.test(o.name)) || outs[0];
    if (pick) sel.value = pick.id;
    usePort();
  }
  function usePort() {
    const id = $("ports").value;
    if (st.inp) st.inp.onmidimessage = null;
    st.out = st.midi && id ? st.midi.outputs.get(id) : null;
    st.inp = null;
    if (st.out) for (const i of st.midi.inputs.values())
      if (i.name === st.out.name || (/fractal|fm-?1/i.test(i.name) && /fractal|fm-?1/i.test(st.out.name))) st.inp = i;
    if (!st.inp && st.midi) st.inp = [...st.midi.inputs.values()][0] || null;
    if (st.inp) st.inp.onmidimessage = (e) => receive(e.data);
    st.connected = false;
    if (!st.out || !st.inp) { status("no MIDI port", "err"); return; }
    status("asking " + st.out.name + " ...");
    send(M.hello());
    setTimeout(() => { if (!st.connected) status("no answer from " + st.out.name + ": FractalScope on it?", "err"); }, 1500);
  }
  function receive(data) {
    if ((data[0] & 0xf0) === 0xc0) { onProgram(data[0] & 15, data[1]); return; }
    if (data[0] !== 0xf0) return;
    const m = F.parse(data);
    if (!m) return;
    for (const w of waiters.slice()) if (w.test(m)) {
      clearTimeout(w.timer);
      waiters = waiters.filter((x) => x !== w);
      w.resolve(m);
    }
    if (m.cmd === F.C.INFO) onInfo(m);
    else if (m.cmd === F.C.GLOBALS) { Object.assign(st.globals, m.values); refresh(); }
    else if (m.cmd === F.C.NAMES) {
      m.names.forEach((n, i) => { const c = st.lib[m.slot][i]; if (!c.chg) c.name = n; });
      drawLib();
      if (m.slot === st.slot) drawSlots();  /* (the PRESET list's names) */
    } else if (m.cmd === F.C.DUMP) {
      const p = asm(m);
      if (p) onDump(p);
    } else if (m.cmd === F.C.END) {
      st.busy = false;
      libStatus("received " + m.count + " presets");
      drawLib();
    } else if (m.cmd === F.C.PERF) {
      onPerf(m);
    } else if (m.cmd === F.C.ACK && m.status) {
      status("FM-1: " + m.error, "err");
    }
  }
  function onInfo(m) {
    const first = !st.connected;
    st.info = m;
    st.connected = true;
    if (m.preVersion !== D.preVersion || m.presetSize !== D.presetSize)
      status("connected, but its presets are version " + m.preVersion + " (this editor: " + D.preVersion + ")", "err");
    else status("connected: " + st.out.name, "ok");
    if (!first && $("follow").checked && st.lastEd >= 0 && m.edSlot !== st.lastEd && m.edSlot < D.nslots) {
      st.slot = m.edSlot;                   /* (ALGO turned on the FM-1, or a Program Change: the editor goes too) */
      build();
      send(M.get(st.slot, 0));
    }
    st.lastEd = m.edSlot;
    drawSlots();
    drawPlay();
    if (first) {
      send(M.globals());
      for (let s = 0; s < D.nslots; s++) send(M.get(s, 0));
      for (let s = 0; s < D.nslots; s++) send(M.names(s));
    }
  }
  let pollAt = 0;
  function onDump(p) {
    const pr = new F.Preset(p.bytes);
    if (!pr.ok()) return;
    if (p.n === 0) {                        /* a working copy: the editor's, unless edited here since it was asked for */
      if (st.lastEdit > pollAt && p.slot === st.slot && Date.now() - st.lastEdit < 1500) return;
      const same = st.work[p.slot].b.every((x, i) => x === pr.b[i]);
      st.work[p.slot] = pr;
      if (p.slot === st.slot && !same) refresh();
      return;
    }
    const c = st.lib[p.slot][p.n - 1];      /* a stored preset: the librarian's */
    c.p = pr;
    c.name = pr.name;
    c.chg = false;
    if (st.busy) {
      const k = p.slot * D.npresets + p.n;
      st.busyAt = Date.now();
      $("libBar").style.width = (100 * k / (D.nslots * D.npresets)) + "%";
      libStatus("receiving " + k + " ...");
      if (k % 8 === 0) drawLib();
    } else drawLib();
  }
  setInterval(() => {                       /* FOLLOW: the slot's sound read back, the slots' state, the globals */
    if (st.busy && Date.now() - st.busyAt > 6000) {   /* (a bulk that stopped: the FM-1 says why) */
      st.busy = false;
      libStatus("the transfer stopped");
      drawLib();
    }
    if (!st.connected || !$("follow").checked || st.busy || document.hidden) return;
    if (Date.now() - st.lastEdit < 1200) return;
    pollAt = Date.now();
    send(M.hello());
    send(M.get(st.slot, 0));
    if ((pollAt / 1500 | 0) % 4 === 0) send(M.globals());
  }, 1500);

  /* ------------------------------------------------------------------ the editor */
  let updaters = [];                        /* each control's refresh from the state */
  function drawSlots() {
    const box = $("slots");
    box.innerHTML = "";
    for (let s = 0; s < D.nslots; s++) {
      const e = D.slotEngine[s] === D.drums ? "DRUMS" : "FRACTAL";
      box.append(el("button", {class: s === st.slot ? "on" : "", onclick: () => { st.slot = s; build(); }},
                    "SLOT " + (s + 1), el("span", {class: "e", textContent: e})));
    }
    const i = st.info && st.info.slots[st.slot];
    $("where").textContent = i && i.dirty ? "(edited on the FM-1)" : "";
    const ps = $("presetSel");
    ps.innerHTML = "";
    for (let n = 1; n <= D.npresets; n++) {
      const nm = st.lib[st.slot][n - 1].name;
      ps.append(el("option", {value: n, textContent: n + (nm ? " " + nm : "")}));
    }
    ps.value = i ? i.preset : "";
  }

  /* ------------------------------------------------------------------ presets by Program Change (Appendix Q) */
  const chOf = (s) => (st.globals[D.P.MCH[s]] | 0) - 1;   /* slot s's MIDI channel, 0-based; -1 off (GLO4) */
  function pickPreset(s, n) {               /* PROGRAM 128: s * 32 + n - 1 on any channel; SLOT: n - 1 on the slot's;
                                               OFF (or no channel): SysEx LOAD */
    const mode = st.globals[D.P.MPC];
    if (mode === D.pc.all) send(M.pc(Math.max(0, chOf(s)), s * D.npresets + n - 1));
    else if (mode === D.pc.slot && chOf(s) >= 0) send(M.pc(chOf(s), n - 1));
    else send(M.load(s, n));
    afterPick(s);
  }
  function afterPick(s) {
    setTimeout(() => { pollAt = Date.now(); st.lastEdit = 0; send(M.get(s, 0)); send(M.hello()); }, 150);
  }
  function onProgram(ch, n) {               /* a Program Change from the FM-1 (a preset picked there): go with it */
    const mode = st.globals[D.P.MPC];
    let s = -1;
    if (mode === D.pc.all) s = n >> 5;
    else if (mode === D.pc.slot) for (let x = 0; x < D.nslots; x++) if (chOf(x) === ch) { s = x; break; }
    if (s < 0 || s >= D.nslots || !$("follow").checked) return;
    if (st.info) st.info.slots[s].preset = n % D.npresets + 1;
    if (s !== st.slot) { st.slot = s; st.lastEd = s; build(); }
    else drawSlots();
    afterPick(s);
  }
  $("presetSel").onchange = () => pickPreset(st.slot, +$("presetSel").value);

  /* ------------------------------------------------------------------ play: transport, keys (Appendix Q) */
  const held = new Map();                   /* note -> slot, while the editor holds it */
  let octBase = 48;                         /* the keybed's lowest C */
  function noteOn(n) {
    if (held.has(n) || n < 0 || n > 127) return;
    held.set(n, st.slot);
    send(M.note(st.slot, n, +$("vel").value));
    const k = document.querySelector(`#keys [data-n="${n}"]`);
    if (k) k.classList.add("down");
  }
  function noteOff(n) {
    if (!held.has(n)) return;
    send(M.note(held.get(n), n, 0));
    held.delete(n);
    const k = document.querySelector(`#keys [data-n="${n}"]`);
    if (k) k.classList.remove("down");
  }
  function allOff() { for (const n of [...held.keys()]) noteOff(n); }
  let mouseDown = false;
  window.addEventListener("pointerup", () => { mouseDown = false; });
  function keyEl(n, cls, text) {
    const k = el("div", {class: cls, textContent: text || ""});
    k.dataset.n = n;
    k.addEventListener("pointerdown", (e) => { e.preventDefault(); mouseDown = true; noteOn(n); });
    k.addEventListener("pointerenter", () => { if (mouseDown) noteOn(n); });
    k.addEventListener("pointerleave", () => noteOff(n));
    k.addEventListener("pointerup", () => noteOff(n));
    return k;
  }
  function drawKeys() {                     /* 3 octaves of keys; on DRUMS, its 8 drums as pads */
    allOff();
    const box = $("keys");
    box.innerHTML = "";
    const drums = D.slotEngine[st.slot] === D.drums;
    box.classList.toggle("pads", drums);
    $("octTxt").textContent = drums ? "" : NOTE[0] + (octBase / 12 - 1);
    for (const id of ["octDn", "octUp", "tLatch", "tKlock"]) $(id).style.display = drums ? "none" : "";
    if (drums) {
      D.tracks.forEach((t, i) => box.append(keyEl(D.trackGm[i], "pad", t)));
      return;
    }
    const W = [0, 2, 4, 5, 7, 9, 11], nW = 3 * 7 + 1;
    const wb = el("div", {class: "whites"});
    box.append(wb);
    for (let o = 0; o <= 3; o++)
      for (const w of W) {
        const n = octBase + 12 * o + w;
        if (o === 3 && w > 0) break;
        wb.append(keyEl(n, "white", w === 0 ? NOTE[0] + (n / 12 - 1) : ""));
      }
    let wi = 0;
    for (let o = 0; o < 3; o++)
      for (const w of W) {
        if (w !== 4 && w !== 11) {          /* a black key after C, D, F, G, A */
          const b = keyEl(octBase + 12 * o + w + 1, "black");
          b.style.left = `calc(${(wi + 1) * 100 / nW}% - ${100 / nW * 0.3}%)`;
          b.style.width = `${100 / nW * 0.6}%`;
          box.append(b);
        }
        wi++;
      }
  }
  const KB = "zsxdcvgbhnjmq2w3er5t6y7ui9o0p";  /* the computer's keys: two rows of a piano and a little more */
  window.addEventListener("keydown", (e) => {
    if (e.repeat || e.metaKey || e.ctrlKey || e.altKey || /INPUT|SELECT|TEXTAREA/.test(document.activeElement.tagName)) return;
    if (!$("editor").classList.contains("on")) return;
    const i = KB.indexOf(e.key.toLowerCase());
    if (i < 0) return;
    e.preventDefault();
    if (D.slotEngine[st.slot] === D.drums) { if (i < D.tracks.length) noteOn(D.trackGm[i]); }
    else noteOn(octBase + i);
  });
  window.addEventListener("keyup", (e) => {
    const i = KB.indexOf(e.key.toLowerCase());
    if (i < 0) return;
    if (D.slotEngine[st.slot] === D.drums) { if (i < D.tracks.length) noteOff(D.trackGm[i]); }
    else noteOff(octBase + i);
  });
  window.addEventListener("blur", allOff);
  $("octDn").onclick = () => { if (octBase > 12) { octBase -= 12; drawKeys(); } };
  $("octUp").onclick = () => { if (octBase < 84) { octBase += 12; drawKeys(); } };
  function playing(s) { return !!(st.info && st.info.slots[s] && st.info.slots[s].playing); }
  function drawPlay() {
    const p = playing(st.slot);
    $("tPlay").classList.toggle("on", p);
    $("tPlay").textContent = p ? "STOP" : "PLAY";
    $("tLatch").classList.toggle("on", !!cur().get(D.P.LATCH));
    $("tKlock").classList.toggle("on", !!cur().get(D.P.KLOCK));
  }
  function transport(s, op) {
    send(M.transport(s, op));
    if (st.info) {                          /* (shown at once; the FM-1's INFO confirms) */
      st.info.slots.forEach((x, i) => {
        if (op >= 2) x.playing = op === 2;
        else if (i === s) x.playing = op === 1;
      });
    }
    drawPlay();
    setTimeout(() => send(M.hello()), 200);
  }
  $("tPlay").onclick = () => transport(st.slot, playing(st.slot) ? 0 : 1);
  $("tAll").onclick = () => transport(0, 2);
  $("tStop").onclick = () => transport(0, 3);
  function perfToggle(id) {                 /* LATCH, KEY LOCK: sent whether or not LIVE is on (they are playing) */
    const v = cur().get(id) ? 0 : 1;
    cur().set(id, v);
    cur().seal();
    st.lastEdit = Date.now();
    send(M.set(st.slot, id, v));
    if (id === D.P.LATCH && !v) allOff();
    refresh();
  }
  let undoTimer = 0;
  async function randomize(undo) {          /* the FM-1 draws (its own RANDOMIZE), then the sound is read back */
    if (!st.connected) { status("connect first", "err"); return; }
    const s = st.slot;
    send(M.randomize(s, undo));
    const a = await await_((m) => m.cmd === F.C.ACK && m.of === F.C.RANDOMIZE, 2000);
    if (!a || a.status) { status(undo ? "too late to undo" : "randomize: " + (a ? a.error : "no answer"), "err"); return; }
    clearTimeout(undoTimer);
    $("rndUndo").disabled = !!undo;
    if (!undo) undoTimer = setTimeout(() => { $("rndUndo").disabled = true; }, 2800);
    st.lastEd = s;
    pollAt = Date.now();
    st.lastEdit = 0;
    send(M.get(s, 0));
    send(M.hello());
  }
  $("rnd").onclick = () => randomize(false);
  $("rndUndo").onclick = () => randomize(true);
  $("tLatch").onclick = () => perfToggle(D.P.LATCH);
  $("tKlock").onclick = () => perfToggle(D.P.KLOCK);
  function valOf(id) { return D.params[id].sc === 1 ? st.globals[id] : cur().get(id); }
  function setVal(id, v) {
    const r = D.params[id];
    v = Math.max(r.lo, Math.min(r.hi, v | 0));
    if (r.sc === 1) { st.globals[id] = v; live(M.set(F.ALL, id, v)); }
    else { cur().set(id, v); cur().seal(); live(M.set(st.slot, id, v)); }
    refresh();
  }
  /* sends after the last move of a drag (a frame's worth later), so a slider doesn't flood the FM-1 */
  const pend = new Map();
  function soon(key, fn) {
    st.lastEdit = Date.now();
    if (pend.has(key)) { pend.set(key, fn); return; }
    pend.set(key, fn);
    setTimeout(() => { const f = pend.get(key); pend.delete(key); f(); }, 30);
  }

  function paramCtl(id, label, opts) {
    const r = D.params[id], n = r.hi - r.lo;
    const row = el("div", {class: "ctl"}), lab = el("label", {textContent: label || r.n, title: r.pg + ": " + r.n});
    row.append(lab);
    if (n <= 24) {
      const s = el("select", {onchange: () => setVal(id, +s.value)});
      for (let v = r.lo; v <= r.hi; v++) s.append(el("option", {value: v, textContent: F.valueText(id, v)}));
      row.append(s);
      updaters.push(() => { s.value = valOf(id); });
    } else {
      const sl = el("input", {type: "range", min: r.lo, max: r.hi, step: 1}), v = el("span", {class: "v"});
      sl.addEventListener("input", () => {
        v.textContent = F.valueText(id, +sl.value);
        soon("p" + id, () => setVal(id, +sl.value));
      });
      sl.addEventListener("dblclick", () => setVal(id, r.def));
      row.append(sl, v);
      updaters.push(() => { sl.value = valOf(id); v.textContent = F.valueText(id, valOf(id)); });
    }
    if (opts && opts.showIf) updaters.push(() => row.classList.toggle("hide", !opts.showIf()));
    return row;
  }
  function compactCtl(id) {                 /* in a table cell: a select, or a slider with its value */
    const r = D.params[id];
    if (r.hi - r.lo <= 24) {
      const s = el("select", {onchange: () => setVal(id, +s.value)});
      for (let v = r.lo; v <= r.hi; v++) s.append(el("option", {value: v, textContent: F.valueText(id, v)}));
      updaters.push(() => { s.value = valOf(id); });
      return s;
    }
    const sl = el("input", {type: "range", min: r.lo, max: r.hi, step: 1, title: r.n}), v = el("span", {class: "v"});
    sl.addEventListener("input", () => { v.textContent = F.valueText(id, +sl.value); soon("p" + id, () => setVal(id, +sl.value)); });
    sl.addEventListener("dblclick", () => setVal(id, r.def));
    updaters.push(() => { sl.value = valOf(id); v.textContent = F.valueText(id, valOf(id)); });
    return el("span", {style: "display:flex;gap:4px;align-items:center"}, sl, v);
  }

  /* a fractal window: FUNCTION, ZOOM, X, Y, DETAIL, MORPH, MORPH2, EDGE (or ETCHSKETCH's drawing) */
  function windowBlock(pw, v) {
    const kind = D.views[v].kind, box = el("div");
    const funcs = [];
    for (let f = 0; f < D.funcs.length; f++) {
      if (kind === "osc" || f < D.nwin || (kind === "lfo" && f === D.chaos)) funcs.push(f);
    }
    function draw() {
      box.innerHTML = "";
      const w = cur().view(pw), fn = D.funcs[w.func] || D.funcs[0];
      const record = kind === "seq" && cur().get(D.P.SSRC);
      const fsel = el("select", {onchange: () => setFunc(+fsel.value)});
      for (const f of funcs) fsel.append(el("option", {value: f, textContent: D.funcs[f].n}));
      if (kind === "seq") fsel.append(el("option", {value: -1, textContent: "RECORD (the recorded steps)"}));
      fsel.value = record ? -1 : w.func;
      box.append(el("div", {class: "ctl"}, el("label", {textContent: "FUNCTION"}), fsel));
      if (record) return;
      if (w.func === D.sketch) { box.append(sketch(pw, w)); return; }
      const lab = (k, d) => fn.lab[k] || d;
      const put = (mut) => {
        const x = cur().view(pw);
        mut(x);
        cur().setView(pw, x);
        cur().seal();
        soon("w" + pw, () => live(M.view(st.slot, pw, cur().viewBytes(pw))));
      };
      /* a slider and its value, which can be typed (in the FM-1's units: for fine moves deep in a zoom) */
      const slider = (label, min, max, step, get, set, text, parse) => {
        const sl = el("input", {type: "range", min, max, step});
        const t = el("input", {class: "v", spellcheck: false, title: parse ? "type a value" : ""});
        t.readOnly = !parse;
        sl.value = get(w);
        t.value = text(get(w));
        sl.addEventListener("input", () => { t.value = text(+sl.value); put((x) => set(x, +sl.value)); });
        if (parse) t.addEventListener("change", () => {
          const k = parse(parseFloat(t.value));
          if (!isFinite(k)) { t.value = text(+sl.value); return; }
          put((x) => set(x, k));
          sl.value = get(cur().view(pw));
          t.value = text(get(cur().view(pw)));
        });
        box.append(el("div", {class: "ctl"}, el("label", {textContent: label}), sl, t));
      };
      const zmin = kind === "osc" ? 0 : fn.zmin, zmax = Math.max(zmin, fn.zmax);
      const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
      if (!fn.live)
        slider(lab(0, "ZOOM"), zmin, zmax, 1, (x) => x.zoom, (x, z) => { x.zoom = clamp(Math.round(z), zmin, zmax); },
               (z) => "2^" + (z / D.zoomPerOct).toFixed(2), (f) => f * D.zoomPerOct);
      if (fn.d2) {                          /* X: the window's centre on the real axis; Y: its scanline */
        slider(lab(1, "X"), -32768, 32767, 1, (x) => (x.x | 0) / 65536, (x, k) => { x.x = Math.round(k * 65536) >>> 0; },
               (k) => (fn.re + k * 65536 * 4 / 4294967296).toFixed(4),
               (f) => clamp((f - fn.re) / 4 * 65536, -32768, 32767.99));
        slider(lab(2, "Y"), -2048, 2048, 1, (x) => x.y * 1024, (x, k) => { x.y = clamp(k / 1024, -2, 2); },
               (k) => (k / 1024).toFixed(4) + "I", (f) => f * 1024);
      } else {                              /* X: the centre's place in the period; Y: the windows' heights */
        slider(lab(1, "X"), 0, 65535, 1, (x) => x.x / 65536, (x, k) => { x.x = Math.round(k * 65536) >>> 0; },
               (k) => (k / 65536).toFixed(4), (f) => (((f % 1) + 1) % 1) * 65536);
        slider(lab(2, "Y"), -2048, 2048, 1, (x) => x.y * 256, (x, k) => { x.y = clamp(k / 256, -8, 8); },
               (k) => (k >= 0 ? "+" : "") + (k / 2.56).toFixed(1) + "%", (f) => f * 2.56);
      }
      if (!fn.basic) slider(lab(3, "DETAIL"), 0, D.detailMax, 1, (x) => x.detail, (x, k) => { x.detail = clamp(Math.round(k), 0, D.detailMax); },
                            (k) => (k / 10).toFixed(1), (f) => f * 10);
      const pct = (k) => (k / 10).toFixed(1) + "%";
      slider(fn.m[0] || "MORPH", 0, D.morphMax, 1, (x) => x.morph, (x, k) => { x.morph = clamp(Math.round(k), 0, D.morphMax); }, pct, (f) => f * 10);
      slider(fn.m[1] || "MORPH2", 0, D.morphMax, 1, (x) => x.morph2, (x, k) => { x.morph2 = clamp(Math.round(k), 0, D.morphMax); }, pct, (f) => f * 10);
      if (!fn.d2) {
        const es = el("select", {onchange: () => { put((x) => { x.edge = +es.value; }); }});
        D.edges.forEach((n, i) => es.append(el("option", {value: i, textContent: n})));
        es.value = w.edge;
        box.append(el("div", {class: "ctl"}, el("label", {textContent: "EDGE"}), es));
      }
    }
    function setFunc(f) {
      st.lastEdit = Date.now();
      if (kind === "seq") {                 /* RECORD: SEQ SOURCE; a function: SOURCE off */
        const rec = f < 0 ? 1 : 0;
        if (cur().get(D.P.SSRC) !== rec) { cur().set(D.P.SSRC, rec); live(M.set(st.slot, D.P.SSRC, rec)); }
        if (f < 0) { cur().seal(); draw(); return; }
      }
      const x = cur().view(pw), fn = D.funcs[f];
      x.func = f;                           /* (on the FM-1, FUNC gives the function its own defaults: read back) */
      x.zoom = Math.max(kind === "osc" ? 0 : fn.zmin, Math.min(fn.zmax, x.zoom));
      if (f === D.sketch) x.raw.fill(0x77, 0, 16);
      cur().setView(pw, x);
      cur().seal();
      draw();
      if ($("live").checked && st.connected) {
        send(M.func(st.slot, pw, f));
        setTimeout(() => { pollAt = Date.now(); st.lastEdit = 0; send(M.get(st.slot, 0)); }, 60);
      }
    }
    updaters.push(() => draw());
    return box;
  }
  function sketch(pw, w) {                  /* ETCHSKETCH: 32 points of 16 levels, drawn with the mouse */
    const cv = el("canvas", {class: "sketch", width: 320, height: 90});
    const g = cv.getContext("2d");
    const paint = () => {
      const x = cur().view(pw);
      g.clearRect(0, 0, 320, 90);
      g.strokeStyle = "#26303b";
      g.beginPath(); g.moveTo(0, 45); g.lineTo(320, 45); g.stroke();
      g.fillStyle = "#5ac8ff";
      for (let i = 0; i < 32; i++) {
        const lv = x.skGet(i), y = 88 - lv * 86 / 15;
        g.fillRect(i * 10 + 1, Math.min(y, 45), 8, Math.max(2, Math.abs(45 - y)));
      }
    };
    let down = false;
    const at = (e) => {
      const r = cv.getBoundingClientRect();
      const i = Math.max(0, Math.min(31, Math.floor((e.clientX - r.left) / r.width * 32)));
      const lv = Math.max(0, Math.min(15, Math.round((1 - (e.clientY - r.top) / r.height) * 15)));
      const x = cur().view(pw);
      x.skSet(i, lv);
      cur().setView(pw, x);
      cur().seal();
      paint();
      soon("w" + pw, () => live(M.view(st.slot, pw, cur().viewBytes(pw))));
    };
    cv.addEventListener("pointerdown", (e) => { down = true; cv.setPointerCapture(e.pointerId); at(e); });
    cv.addEventListener("pointermove", (e) => { if (down) at(e); });
    cv.addEventListener("pointerup", () => { down = false; });
    paint();
    const sm = el("select", {onchange: () => {
      const x = cur().view(pw); x.rsv = +sm.value; cur().setView(pw, x); cur().seal();
      live(M.view(st.slot, pw, cur().viewBytes(pw)));
    }});
    ["STEPS", "LINES", "CURVES"].forEach((n, i) => sm.append(el("option", {value: i, textContent: n})));
    sm.value = w.rsv;
    return el("div", null, cv, el("div", {class: "ctl"}, el("label", {textContent: "SMOOTH"}), sm));
  }

  function oscTable() {
    const t = el("table", {class: "t"}, el("tr", null, el("th"), el("th", {textContent: "PITCH"}),
                                         el("th", {textContent: "DETUNE"}), el("th", {textContent: "MODE"})));
    D.osc.forEach((o, k) => t.append(el("tr", null, el("td", {textContent: "OSC" + (k + 1)}), el("td", null, compactCtl(o[1])),
                                         el("td", null, compactCtl(o[2])), el("td", null, o[3] >= 0 ? compactCtl(o[3]) : "--"))));
    return t;
  }
  function trackTable(bases) {
    const t = el("table", {class: "t"});
    t.append(el("tr", null, el("th"), ...bases.map((b) => el("th", {textContent: D.params[b].n}))));
    D.tracks.forEach((n, k) => t.append(el("tr", null, el("td", {textContent: n}),
                                             ...bases.map((b) => el("td", null, compactCtl(b + k))))));
    return t;
  }
  function matrix() {
    const box = el("div"), dests = D.dests[engIdx(st.slot)];
    for (let i = 0; i < D.nrows; i++) {
      const src = el("select"), dst = el("select"), dep = el("input", {type: "range", min: -100, max: 100, step: 1});
      const v = el("span", {class: "v"});
      for (const [n, name] of D.sources) src.append(el("option", {value: n, textContent: name}));
      for (const [id, name] of dests) dst.append(el("option", {value: id, textContent: name}));
      const put = () => {
        const r = {src: +src.value, dst: +dst.value, depth: +dep.value};
        v.textContent = (r.depth > 0 ? "+" : "") + r.depth + "%";
        cur().setRow(i, r);
        cur().seal();
        soon("r" + i, () => live(M.row(st.slot, i, r)));
      };
      src.onchange = dst.onchange = put;
      dep.oninput = put;
      dep.ondblclick = () => { dep.value = 0; put(); };
      updaters.push(() => {
        const r = cur().row(i);
        src.value = r.src;
        if (![...dst.options].some((o) => +o.value === r.dst))
          dst.append(el("option", {value: r.dst, textContent: D.params[r.dst] ? D.params[r.dst].pg + ":" + D.params[r.dst].n : "?"}));
        dst.value = r.dst;
        dep.value = r.depth;
        v.textContent = (r.depth > 0 ? "+" : "") + r.depth + "%";
        box.children[i].style.opacity = r.src ? 1 : 0.55;
      });
      box.append(el("div", {class: "mrow"}, el("span", {textContent: i + 1}), src, dst, dep, v));
    }
    return box;
  }
  function steps() {                        /* the recorded steps: the fractal's (GEN), a rest, SUSTAIN or a note */
    const box = el("div", {class: "steps"});
    const sendSteps = () => soon("steps", () => live(M.steps(st.slot, cur().rec)));
    for (let i = 0; i < D.nsteps; i++) {
      const s = el("select"), vel = el("input", {type: "number", min: 1, max: 127, title: "velocity"});
      s.append(el("option", {value: 0, textContent: "GEN"}), el("option", {value: 1, textContent: "REST"}),
               el("option", {value: 2, textContent: "SUST"}));
      for (let n = 3; n < 128; n++) s.append(el("option", {value: n, textContent: noteName(n)}));
      const put = () => {
        const n = +s.value;
        cur().setStep(i, n, n >= 3 ? Math.max(1, Math.min(127, +vel.value || 100)) : 0);
        cur().seal();
        vel.disabled = n < 3;
        sendSteps();
      };
      s.onchange = vel.onchange = put;
      updaters.push(() => {
        const x = cur().step(i);
        s.value = x.note;
        vel.value = x.note >= 3 ? x.vel : "";
        vel.disabled = x.note < 3;
        box.children[i].style.opacity = i < cur().get(D.P.STEPS) ? 1 : 0.4;
      });
      box.append(el("div", {class: "step"}, el("span", {textContent: i + 1}), s, vel));
    }
    return box;
  }
  function drumGrid() {                     /* each track's own steps: off, hit, accent (a click turns them) */
    const box = el("div", {class: "grid"});
    D.tracks.forEach((n, tr) => {
      box.append(el("span", {textContent: n}));
      for (let i = 0; i < 32; i++) {
        const c = el("i", {class: i % 4 === 0 ? "beat" : "", title: n + " step " + (i + 1)});
        c.addEventListener("click", (e) => {
          const v = e.shiftKey ? 0 : (cur().drum(tr, i) + 1) % 3;
          cur().setDrum(tr, i, v);
          cur().seal();
          paint(c, v);
          soon("steps", () => live(M.steps(st.slot, cur().rec)));
        });
        const paint = (c, v) => { c.classList.toggle("h", v === 1); c.classList.toggle("a", v === 2); };
        updaters.push(() => paint(c, cur().drum(tr, i)));
        box.append(c);
      }
    });
    return el("div", null, box, el("div", {class: "sub", textContent:
      "A TRACK PLAYS THESE WHEN ITS FUNCTION IS RECORD. CLICK: OFF, HIT, ACCENT; SHIFT-CLICK: OFF"}));
  }

  function build() {                        /* the slot's sections, every value at once */
    updaters = [];
    drawKeys();
    const box = $("sections");
    box.innerHTML = "";
    drawSlots();
    for (const sec of D.sections[engIdx(st.slot)]) {
      const card = el("div", {class: "card" + (sec.g ? " global" : "")});
      const h = el("h3", null, sec.t, el("small", {textContent: sec.s + (sec.g ? " (EVERY SLOT)" : "")}));
      if (sec.sw >= 0) {
        const cb = el("input", {type: "checkbox", onchange: () => setVal(sec.sw, cb.checked ? 1 : 0)});
        h.append(el("label", {class: "sw"}, cb, " " + D.params[sec.sw].n));
        updaters.push(() => { cb.checked = !!valOf(sec.sw); card.classList.toggle("off", !valOf(sec.sw)); });
      }
      card.append(h);
      const names = sec.items.filter((x) => x.k === "p").map((x) => D.params[x.a].n);
      const dup = (n) => names.filter((m) => m === n).length > 1;
      for (let i = 0; i < sec.items.length; i++) {
        const it = sec.items[i];
        if (it.k === "p") {
          const r = D.params[it.a];
          let label = r.n, showIf = null;
          if (it.b < 0) { const sid = -1 - it.b; showIf = () => !valOf(sid); }
          else if (it.b > 0) { const sid = it.b - 1; showIf = () => !!valOf(sid); label += " (SYNC)"; }
          else if (dup(r.n)) label = r.pg + " " + r.n;
          card.append(paramCtl(it.a, label, {showIf}));
        } else if (it.k === "win") {
          card.append(windowBlock(it.a, it.b));
        } else if (it.k === "oscs") {
          card.append(oscTable());
        } else if (it.k === "tracks") {
          const bases = [it.a];
          while (i + 1 < sec.items.length && sec.items[i + 1].k === "tracks") bases.push(sec.items[++i].a);
          card.append(trackTable(bases));
          card.classList.add("wide");
        } else if (it.k === "mtx") {
          card.append(matrix());
          card.classList.add("wide");
        } else if (it.k === "steps") {
          card.append(steps());
          card.classList.add("wide");
        } else if (it.k === "grid") {
          card.append(drumGrid());
          card.classList.add("wide");
        }
      }
      box.append(card);
    }
    refresh();
  }
  function refresh() {
    const n = $("name");
    if (document.activeElement !== n) n.value = cur().name;
    for (const u of updaters) u();
    drawPlay();
  }

  $("name").addEventListener("change", () => {
    cur().name = $("name").value;
    cur().seal();
    $("name").value = cur().name;
    live(M.name(st.slot, cur().name));
  });
  $("connect").onclick = connect;
  $("ports").onchange = usePort;
  $("pull").onclick = () => { pollAt = Date.now(); st.lastEdit = 0; send(M.get(st.slot, 0)); };
  $("push").onclick = () => { for (const f of M.dump(st.slot, 0, cur().seal().b)) send(f); };
  for (let n = 1; n <= D.npresets; n++) $("storeTo").append(el("option", {value: n, textContent: "INTO " + n}));
  $("store").onclick = async () => {
    const n = +$("storeTo").value;
    if (!confirm(`Store slot ${st.slot + 1}'s sound over its preset ${n} on the FM-1?`)) return;
    send(M.store(st.slot, n));
    const a = await await_((m) => m.cmd === F.C.ACK && m.of === F.C.STORE, 3000);
    status(a ? (a.status ? "store: " + a.error : `stored as preset ${n}`) : "no answer", a && !a.status ? "ok" : "err");
    send(M.names(st.slot));
  };
  function download(name, frames) {
    const n = frames.reduce((a, f) => a + f.length, 0), b = new Uint8Array(n);
    let o = 0;
    for (const f of frames) { b.set(f, o); o += f.length; }
    const a = el("a", {href: URL.createObjectURL(new Blob([b], {type: "application/octet-stream"})), download: name});
    document.body.append(a);
    a.click();
    a.remove();
  }
  const fileName = (s) => s.replace(/[^A-Z0-9]+/gi, "_").replace(/^_|_$/g, "") || "INIT";
  $("saveSyx").onclick = () => download(fileName(cur().name) + ".syx", M.dump(st.slot, 0, cur().seal().b));
  async function readPresets(file) {        /* every preset in a .syx file: {slot, n, preset} */
    const b = new Uint8Array(await file.arrayBuffer()), a = F.Assembler(), out = [];
    for (const f of F.splitFrames(b)) {
      const p = a(F.parse(f));
      if (p) { const pr = new F.Preset(p.bytes); if (pr.ok()) out.push({slot: p.slot, n: p.n, preset: pr}); }
    }
    return out;
  }
  $("openSyx").onchange = async (e) => {
    const file = e.target.files[0];
    e.target.value = "";
    if (!file) return;
    const ps = await readPresets(file);
    const p = ps.find((x) => x.preset.engine === D.slotEngine[st.slot]);
    if (!p) { status(ps.length ? "that file's sound is for another kind of slot" : "no FractalScope preset in that file", "err"); return; }
    st.work[st.slot] = p.preset;
    refresh();
    if ($("live").checked) for (const f of M.dump(st.slot, 0, p.preset.b)) send(f);
  };

  /* ------------------------------------------------------------------ the librarian */
  function libStatus(t) { $("libStatus").textContent = t; }
  function drawLib() {
    const g = $("libGrid");
    g.innerHTML = "";
    for (let s = 0; s < D.nslots; s++) {
      const col = el("div", {class: "col"}, el("h4", {textContent: `SLOT ${s + 1} ` + (D.slotEngine[s] === D.drums ? "DRUMS" : "FRACTAL")}));
      for (let n = 0; n < D.npresets; n++) {
        const c = st.lib[s][n];
        const sel = st.sel && st.sel[0] === s && st.sel[1] === n;
        const cell = el("div", {class: "cell" + (sel ? " sel" : "") + (c.chg ? " chg" : "") + (c.p ? "" : " empty"),
                                draggable: !!c.p}, el("b", {textContent: n + 1}), c.name || (c.p ? c.p.name : "--"));
        cell.onclick = () => { st.sel = [s, n]; drawLib(); };
        cell.ondblclick = () => { st.sel = [s, n]; editSelected(); };
        cell.ondragstart = (e) => e.dataTransfer.setData("text/plain", s + "," + n);
        cell.ondragover = (e) => { e.preventDefault(); cell.classList.add("over"); };
        cell.ondragleave = () => cell.classList.remove("over");
        cell.ondrop = (e) => {
          e.preventDefault();
          const [fs, fn] = e.dataTransfer.getData("text/plain").split(",").map(Number);
          if (engIdx(fs) !== engIdx(s)) { libStatus("a DRUMS preset only goes in slot 4, a FRACTAL one in 1-3"); drawLib(); return; }
          const a = st.lib[fs][fn], b = st.lib[s][n];
          st.lib[fs][fn] = b;
          st.lib[s][n] = a;
          if (a.p || a.name) a.chg = true;
          if (b.p || b.name) b.chg = true;
          st.sel = [s, n];
          drawLib();
        };
        col.append(cell);
      }
      g.append(col);
    }
  }
  $("libGet").onclick = () => {
    if (!st.connected) { libStatus("connect first"); return; }
    st.busy = true;
    st.busyAt = Date.now();
    $("libBar").style.width = "0";
    libStatus("asking for 128 presets ...");
    send(M.bulk(F.ALL));
  };
  async function sendList(list) {           /* presets to their places on the FM-1, each after the last one's ACK */
    if (!st.connected) { libStatus("connect first"); return; }
    st.busy = true;
    let i = 0;
    for (const [s, n] of list) {
      const c = st.lib[s][n];
      if (!c.p) continue;
      c.p.name = c.name || c.p.name;
      for (const f of M.dump(s, n + 1, c.p.seal().b)) send(f);
      const a = await await_((m) => m.cmd === F.C.ACK && m.of === F.C.DUMP && m.slot === s && m.n === n + 1, 4000);
      if (!a || a.status) { libStatus(`slot ${s + 1} preset ${n + 1}: ` + (a ? a.error : "no answer")); st.busy = false; return; }
      c.chg = false;
      $("libBar").style.width = (100 * ++i / list.length) + "%";
      libStatus(`sent ${i} of ${list.length}`);
    }
    st.busy = false;
    libStatus(`sent ${i} presets`);
    drawLib();
  }
  const allPlaces = () => { const l = []; for (let s = 0; s < D.nslots; s++) for (let n = 0; n < D.npresets; n++) l.push([s, n]); return l; };
  $("libSendChanged").onclick = () => sendList(allPlaces().filter(([s, n]) => st.lib[s][n].chg));
  $("libSendAll").onclick = () => {
    if (confirm("Send every preset in the librarian to the FM-1, over the ones there?"))
      sendList(allPlaces().filter(([s, n]) => st.lib[s][n].p));
  };
  $("libSave").onclick = () => {
    const fr = [];
    for (const [s, n] of allPlaces()) if (st.lib[s][n].p) fr.push(...M.dump(s, n + 1, st.lib[s][n].p.seal().b));
    if (fr.length) download("FRACTALSCOPE_LIBRARY.syx", fr);
    else libStatus("nothing to save: get the presets or open a file first");
  };
  $("libOpen").onchange = async (e) => {
    let placed = 0, other = 0;
    for (const file of e.target.files) {
      for (const p of await readPresets(file)) {
        let s = p.slot, n = p.n - 1;
        if (p.n === 0) {                    /* a single sound (no place of its own): the selected place */
          if (!st.sel) { other++; continue; }
          [s, n] = st.sel;
        }
        if (D.slotEngine[s] !== p.preset.engine) { other++; continue; }
        st.lib[s][n] = {p: p.preset, name: p.preset.name, chg: true};
        placed++;
      }
    }
    e.target.value = "";
    libStatus(`opened: ${placed} presets placed` + (other ? `, ${other} not (another kind of slot, or no place selected)` : ""));
    drawLib();
  };
  function editSelected() {
    if (!st.sel) { libStatus("select a preset first"); return; }
    const [s, n] = st.sel, c = st.lib[s][n];
    if (!c.p) { libStatus("only its name is here: Get all from FM-1 first"); return; }
    st.slot = s;
    st.work[s] = c.p.clone();
    $("storeTo").value = n + 1;
    document.querySelector('[data-tab="editor"]').click();
    build();
    if (st.connected && $("live").checked) for (const f of M.dump(s, 0, st.work[s].b)) send(f);
  }
  $("libEdit").onclick = editSelected;
  $("libOne").onclick = () => {
    if (!st.sel) { libStatus("select a preset first"); return; }
    const [s, n] = st.sel, c = st.lib[s][n];
    if (c.p) download(fileName(c.p.name) + ".syx", M.dump(s, n + 1, c.p.seal().b));
  };

  /* ------------------------------------------------------------------ performance (Appendix W) */
  const perf = {lines: [], on: false, last: 0};
  const oscN = (c) => (c / 8).toFixed(1);   /* chunks in a block (8 of them) -> oscillators that ran */
  const PERF_COLS = ["time", "uptime_s", "avg_pct", "peak_pct", "xruns", "shed", "worst_pct", "stage", "page", "voices",
                     "notes", "osc_table", "osc_fade", "osc_slow", "osc_string", "osc_chaos", "drums", "slots", "reverb",
                     ...F.STAGES.map((s) => "hot_" + s), "ever_pct", "ever_stage", "ever_page",
                     ...F.PARTS.flatMap((p) => ["t_" + p + "_avg", "t_" + p + "_max"]),
                     ...F.STAGES.flatMap((s) => ["st_" + s + "_blocks", "st_" + s + "_avg"])];
  function perfRow(m) {
    const w = m.second, e = m.ever;
    return [new Date().toISOString(), m.uptime, m.avg, m.peak, m.xruns, m.shed, w.load, w.stage, w.pageName, w.voices,
            w.notes, oscN(w.tab), oscN(w.fade), oscN(w.slow), oscN(w.string), oscN(w.chaos), oscN(w.drum),
            oscN(w.slots), w.reverb ? 1 : 0, ...F.STAGES.map((s) => w.hot[s] || 0), e.load, e.stage, e.pageName,
            ...F.PARTS.flatMap((p) => m.parts[p] ? [m.parts[p].avg, m.parts[p].max] : ["", ""]),
            ...F.STAGES.flatMap((s) => m.stages[s] ? [m.stages[s].n, m.stages[s].avg] : ["", ""])];
  }
  function onPerf(m) {
    perf.last = Date.now();
    perf.lines.push({m, row: perfRow(m)});
    if (perf.lines.length > 36000) perf.lines.shift();   /* (10 hours) */
    drawPerf();
  }
  function drawPerf() {
    const L = perf.lines, n = L.length;
    $("perfStatus").textContent = (perf.on ? "logging" : "not logging") + " \u00b7 " + n + " lines";
    const sum = $("perfSum");
    sum.innerHTML = "";
    if (n) {
      const m = L[n - 1].m;
      let hot = 0, over = 0, worst = 0;
      for (const l of L) {
        worst = Math.max(worst, l.m.second.load);
        over += l.m.second.load >= 100 ? 1 : 0;
        for (const s of F.STAGES) hot += l.m.second.hot[s] || 0;
      }
      const item = (k, v, bad) => sum.append(el("span", null, k + " ", el("b", {class: bad ? "bad" : "", textContent: v})));
      item("NOW", m.avg + "%");
      item("PEAK", m.peak + "%", m.peak >= 90);
      item("WORST LOGGED", worst + "%", worst >= 100);
      item("SECONDS WITH A BLOCK OVER 100%", String(over), over > 0);
      item("HOT BLOCKS", String(hot));
      item("XRUNS", String(m.xruns), m.xruns > 0);
      item("SHED", String(m.shed), m.shed > 0);
      item("WORST SINCE START", m.ever.load + "% in " + m.ever.stage + " on " + m.ever.pageName, m.ever.load >= 100);
      if (Object.keys(m.parts).length) {    /* (version 2) where the time went in the last second, and by stage */
        const br = () => sum.append(el("span", {style: "flex-basis:100%;height:0"}));
        br();
        sum.append(el("span", null, "TIME (average / most):"));
        for (const p of F.PARTS) if (m.parts[p] && (m.parts[p].max >= 0.5 || p === "VOICES"))
          item(p, m.parts[p].avg.toFixed(1) + " / " + m.parts[p].max.toFixed(1) + "%");
        br();
        sum.append(el("span", null, "LOAD BY MAIN-LOOP STAGE (blocks, average):"));
        for (const s of F.STAGES) if (m.stages[s] && m.stages[s].n)
          item(s, m.stages[s].n + ", " + m.stages[s].avg.toFixed(1) + "%");
      }
    }
    const cv = $("perfGraph"), g = cv.getContext("2d"), W = cv.width, H = cv.height, top = 150;
    g.clearRect(0, 0, W, H);
    const y = (p) => H - 4 - Math.min(p, top) / top * (H - 8);
    g.strokeStyle = "#26303b";
    for (const p of [25, 50, 75, 100]) { g.beginPath(); g.moveTo(0, y(p)); g.lineTo(W, y(p)); g.stroke(); }
    g.strokeStyle = "#ff6b6b55"; g.beginPath(); g.moveTo(0, y(100)); g.lineTo(W, y(100)); g.stroke();
    const shown = L.slice(-W / 2), dx = 2;
    const line = (f, c) => {
      g.strokeStyle = c; g.beginPath();
      shown.forEach((l, i) => { const v = y(f(l.m)); if (i) g.lineTo(i * dx, v); else g.moveTo(0, v); });
      g.stroke();
    };
    line((m) => m.second.load, "#ff6b6b");
    line((m) => m.peak, "#ffb347");
    line((m) => m.avg, "#5ac8ff");
    const t = $("perfTab");
    t.innerHTML = "";
    const hd = ["uptime", "avg", "peak", "worst", "in", "on page", "voices", "notes", "table", "fade", "slow", "string",
                "chaos", "drums", "hot", "xruns", "t voices", "t drums", "t fx", "t reverb", "t control"];
    const tp = (m, ...ps) => ps.some((p) => m.parts[p]) ? ps.reduce((a, p) => a + (m.parts[p] ? m.parts[p].avg : 0), 0)
                                                          .toFixed(1) + "%" : "-";
    t.append(el("tr", null, ...hd.map((h) => el("th", {textContent: h}))));
    for (const l of L.slice(-200).reverse()) {
      const m = l.m, w = m.second, hot = F.STAGES.filter((s) => w.hot[s]).map((s) => s + " " + w.hot[s]).join(", ");
      t.append(el("tr", null, ...[m.uptime + " s", m.avg + "%", m.peak + "%", w.load + "%", w.stage, w.pageName, w.voices,
        w.notes, oscN(w.tab), oscN(w.fade), oscN(w.slow), oscN(w.string), oscN(w.chaos), oscN(w.drum), hot || "-",
        m.xruns, tp(m, "VOICES"), tp(m, "DRUMS"), tp(m, "FX1", "FX2", "FX3", "FX4"), tp(m, "REVERB"), tp(m, "CONTROL")]
        .map((v) => el("td", {textContent: String(v)}))));
    }
  }
  function perfMode(mode) {
    if (!st.connected) { status("connect the FM-1 first", "err"); return; }
    perf.on = mode === 2;
    send(M.perf(mode));
    drawPerf();
  }
  $("perfStart").onclick = () => perfMode(2);
  $("perfStop").onclick = () => perfMode(0);
  $("perfClear").onclick = () => { perf.lines = []; drawPerf(); };
  $("perfSave").onclick = () => {
    const q = (v) => /[",\n]/.test(String(v)) ? '"' + String(v).replace(/"/g, '""') + '"' : String(v);
    const text = [PERF_COLS.join(","), ...perf.lines.map((l) => l.row.map(q).join(","))].join("\n") + "\n";
    const a = el("a", {href: URL.createObjectURL(new Blob([text], {type: "text/csv"})),
                       download: "fractalscope-load-" + new Date().toISOString().replace(/[:.]/g, "-").slice(0, 19) + ".csv"});
    document.body.append(a);
    a.click();
    a.remove();
  };
  setInterval(() => {                       /* (the FM-1 stops reporting if it loses the editor: start again) */
    if (perf.on && st.connected && Date.now() - perf.last > 3000) { send(M.perf(2)); perf.last = Date.now(); }
  }, 1000);
  drawPerf();

  for (const t of document.querySelectorAll(".tab")) t.onclick = () => {
    for (const x of document.querySelectorAll(".tab")) x.classList.toggle("on", x === t);
    for (const v of document.querySelectorAll(".view")) v.classList.toggle("on", v.id === t.dataset.tab);
    if (t.dataset.tab === "library") drawLib();
  };
  build();
  drawLib();
})();
