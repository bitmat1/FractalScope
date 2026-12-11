/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope's SysEx (docs/PLAN-V2.md Appendix P) and its stored preset, for the web editor and for node (the host
 * harness's check, host/sysex_check.js). Frames: F0 7D 46 52 cmd body sum F7, sum = the body's bytes added & 7F;
 * numbers in 7-bit bytes, the lowest first; a preset's bytes packed 7 to 8 (each group's first byte: their top bits).
 * Needs FRACTAL_DATA (fractal_data.js, made by the harness from the firmware's own tables). */
(function (root) {
  "use strict";
  const D = typeof FRACTAL_DATA !== "undefined" ? FRACTAL_DATA : require("./fractal_data.js");
  const H = [0x7d, 0x46, 0x52];
  const C = {HELLO: 0x01, INFO: 0x02, GET: 0x10, BULK: 0x11, GLOBALS_GET: 0x12, NAMES_GET: 0x13, PERF_GET: 0x14,
             DUMP: 0x20, GLOBALS: 0x22, NAMES: 0x23, PERF: 0x24, SET: 0x30, VIEW: 0x31, ROW: 0x32, NAME: 0x33, STEPS: 0x34, FUNC: 0x35, TRANSPORT: 0x36,
             NOTE: 0x37, RANDOMIZE: 0x38, LOAD: 0x40,
             STORE: 0x41, ACK: 0x50, END: 0x51};
  const ERR = ["OK", "BAD FRAME", "WRONG ENGINE", "NEWER FIRMWARE'S", "BUSY", "FLASH FAILED", "OUT OF RANGE"];
  const ALL = 0x7f;
  /* (Appendix W) PERF: what the main loop was doing when a block's render came (app.c ML_*) */
  const STAGES = ["IDLE", "INPUT", "MATRIX", "TABLES", "DRAW", "STORE", "SYSEX", "OTHER", "SAVER"];
  /* ... and the render's parts whose time PERF version 2 reports (app.c PR_NAME) */
  const PARTS = ["START", "CONTROL", "VOICES", "DRUMS", "FX1", "FX2", "FX3", "FX4", "REVERB", "OUTPUT", "APP"];
  const PART = D.presetSize / 2;

  function pack7(b) {
    const o = [];
    for (let i = 0; i < b.length; i += 7) {
      const m = Math.min(7, b.length - i);
      let hi = 0;
      for (let j = 0; j < m; j++) hi |= (b[i + j] >> 7) << j;
      o.push(hi);
      for (let j = 0; j < m; j++) o.push(b[i + j] & 0x7f);
    }
    return o;
  }
  function packedLen(n) { return n + Math.ceil(n / 7); }
  function unpack7(p, n) {
    if (p.length !== packedLen(n)) return null;
    const o = new Uint8Array(n);
    let k = 0;
    for (let i = 0; i < n; i += 7) {
      const m = Math.min(7, n - i), hi = p[k++];
      for (let j = 0; j < m; j++) o[i + j] = p[k++] | ((hi >> j) & 1) << 7;
    }
    return o;
  }
  function frame(cmd, body) {
    let sum = 0;
    const b = body.map((x) => x & 0x7f);
    for (const x of b) sum += x;
    return new Uint8Array([0xf0, ...H, cmd, ...b, sum & 0x7f, 0xf7]);
  }
  const i14 = (v) => [v & 127, (v >> 7) & 127];
  const v21 = (v) => { v &= 0xffff; return [v & 127, (v >> 7) & 127, v >> 14]; };

  /* a frame in (F0 .. F7): {cmd, body} or null (not FractalScope's, or a bad sum) */
  function parse(f) {
    if (f.length < 7 || f[0] !== 0xf0 || f[f.length - 1] !== 0xf7 || f[1] !== H[0] || f[2] !== H[1] || f[3] !== H[2])
      return null;
    const body = f.slice(5, f.length - 2);
    let sum = 0;
    for (const x of body) sum += x;
    if ((sum & 0x7f) !== f[f.length - 2]) return null;
    const cmd = f[4], m = {cmd, body};
    if (cmd === C.INFO) {
      m.proto = body[0];
      m.preVersion = body[1] | body[2] << 7;
      m.nparam = body[3] | body[4] << 7;
      m.presetSize = body[5] | body[6] << 7;
      m.nslots = body[7];
      m.npresets = body[8];
      m.edSlot = body[9];
      m.slots = [];
      for (let s = 0; s < m.nslots; s++)
        m.slots.push({engine: body[10 + 3 * s], preset: body[11 + 3 * s], dirty: body[12 + 3 * s]});
      const pm = body[10 + 3 * m.nslots];  /* (Appendix Q) the sequences playing, a bit a slot */
      m.slots.forEach((x, s) => { x.playing = pm !== undefined && !!(pm >> s & 1); });
    } else if (cmd === C.DUMP) {
      m.slot = body[0];
      m.n = body[1];
      m.part = body[2];
      m.parts = body[3];
      m.bytes = unpack7(body.slice(4), PART);
    } else if (cmd === C.ACK) {
      m.of = body[0];
      m.status = body[1];
      m.slot = body[2];
      m.n = body[3];
      m.error = ERR[body[1]] || "ERROR " + body[1];
    } else if (cmd === C.END) {
      m.count = body[0] | body[1] << 7;
    } else if (cmd === C.NAMES) {
      m.slot = body[0];
      m.names = [];
      for (let n = 0; n < D.npresets; n++)
        m.names.push(String.fromCharCode(...body.slice(1 + 16 * n, 17 + 16 * n)).trimEnd());
    } else if (cmd === C.PERF && body[0] >= 1) {   /* (Appendix W) the audio load and the worst blocks */
      const nml = body[1];
      let k = 2;
      const b7 = () => body[k++], b14 = () => { const v = body[k] | body[k + 1] << 7; k += 2; return v; };
      const rec = () => {
        const r = {load: b14(), stage: STAGES[b7()] || "?", page: b7(), voices: b7(), notes: b7(), tab: b14(),
                   fade: b14(), slow: b14(), string: b14(), chaos: b14(), drum: b14(), slots: b14(), reverb: b14(),
                   hot: {}};
        r.pageName = (D.pages && D.pages[r.page]) || String(r.page);
        for (let i = 0; i < nml; i++) r.hot[STAGES[i] || "S" + i] = b14();
        return r;
      };
      m.uptime = body[k] | body[k + 1] << 7 | body[k + 2] << 14;
      k += 3;
      m.avg = b14();
      m.peak = b14();
      m.xruns = b14();
      m.shed = b14();
      m.second = rec();
      m.ever = rec();
      m.parts = {};                         /* (version 2) the last second: each part's average and most, % of a block */
      m.stages = {};                        /* ... each main-loop stage's blocks and their average load (%) */
      if (body[0] >= 2) {
        const np = b7();
        for (let i = 0; i < np; i++) m.parts[PARTS[i] || "P" + i] = {avg: b14() / 10, max: b14() / 10};
        for (let i = 0; i < nml; i++) m.stages[STAGES[i] || "S" + i] = {n: b14(), avg: b14() / 10};
      }
    } else if (cmd === C.GLOBALS) {
      m.values = {};
      for (let i = 0; i < body[0]; i++) {
        const o = 1 + 5 * i, id = body[o] | body[o + 1] << 7;
        let v = body[o + 2] | body[o + 3] << 7 | body[o + 4] << 14;
        m.values[id] = (v << 16) >> 16;
      }
    }
    return m;
  }

  /* the frames of a .syx file (or a run of bytes): each F0 .. F7 */
  function splitFrames(bytes) {
    const out = [];
    let st = -1;
    for (let i = 0; i < bytes.length; i++) {
      if (bytes[i] === 0xf0) st = i;
      else if (bytes[i] === 0xf7 && st >= 0) { out.push(bytes.slice(st, i + 1)); st = -1; }
    }
    return out;
  }

  /* DUMP parts put together: feed it parsed DUMPs; it gives {slot, n, bytes} once both parts of one are in */
  function Assembler() {
    let cur = null;
    return function (m) {
      if (!m || m.cmd !== C.DUMP || !m.bytes || m.parts !== 2) return null;
      if (m.part === 0 || !cur || cur.slot !== m.slot || cur.n !== m.n)
        cur = {slot: m.slot, n: m.n, bytes: new Uint8Array(D.presetSize), got: 0};
      cur.bytes.set(m.bytes, PART * m.part);
      cur.got |= 1 << m.part;
      if (cur.got !== 3) return null;
      const r = {slot: cur.slot, n: cur.n, bytes: cur.bytes};
      cur = null;
      return r;
    };
  }

  /* ------------------------------------------------------------------ the stored preset */
  function fnv(b, n) {
    let h = 2166136261;
    for (let i = 0; i < n; i++) h = Math.imul(h ^ b[i], 16777619) >>> 0;
    return h >>> 0;
  }
  const O = D.off;
  class Preset {
    constructor(bytes) {
      this.b = new Uint8Array(D.presetSize);
      if (bytes) this.b.set(bytes);
      this.dv = new DataView(this.b.buffer);
    }
    static init(engine) {          /* INIT: the registry's defaults (the windows: as the FM-1 has them, from a dump) */
      const p = new Preset();
      p.dv.setUint32(O.magic, D.magic, true);
      p.dv.setUint16(O.version, D.preVersion, true);
      p.dv.setUint16(O.nvals, D.nparam, true);
      for (const r of D.params) p.set(r.id, r.def);
      p.set(D.P.ENGINE, engine);
      p.name = "INIT";
      p.seal();
      return p;
    }
    clone() { return new Preset(this.b); }
    get magic() { return this.dv.getUint32(O.magic, true); }
    get version() { return this.dv.getUint16(O.version, true); }
    get nvals() { return this.dv.getUint16(O.nvals, true); }
    crcOk() { return this.dv.getUint32(O.crc, true) === fnv(this.b, O.crc); }
    /* (Appendix S) a version-11 preset (a library saved before): its LFOs' SYNC RATEs moved on, as the FM-1 does */
    upgrade() {
      if (this.magic === D.magic && this.version === D.ldiv.ver && this.crcOk()) {
        for (const id of D.ldiv.ids) this.set(id, Math.max(0, Math.min(this.get(id) + D.ldiv.add, D.params[id].hi)));
        this.seal();
      }
      return this;
    }
    ok() { this.upgrade(); return this.magic === D.magic && this.version === D.preVersion && this.crcOk(); }
    seal() {
      this.dv.setUint32(O.magic, D.magic, true);
      this.dv.setUint16(O.version, D.preVersion, true);
      this.dv.setUint16(O.nvals, D.nparam, true);
      this.dv.setUint32(O.crc, fnv(this.b, O.crc), true);
      return this;
    }
    get name() {
      let s = "";
      for (let i = 0; i < D.nameMax + 2; i++) {
        const c = this.b[O.name + i];
        if (!c) break;
        s += String.fromCharCode(c);
      }
      return s;
    }
    set name(s) {
      s = String(s).toUpperCase().replace(/[^ A-Z0-9\-!?.'&+]/g, " ").slice(0, D.nameMax).trimEnd() || "INIT";
      for (let i = 0; i < D.nameMax + 2; i++) this.b[O.name + i] = i < s.length ? s.charCodeAt(i) : 0;
    }
    get(id) { return id < this.nvals ? this.dv.getInt16(O.val + 2 * id, true) : D.params[id].def; }
    set(id, v) { this.dv.setInt16(O.val + 2 * id, v, true); }
    get engine() { return this.get(D.P.ENGINE); }
    /* window pw's 20 bytes (fr_view_t, as stored; LFO3's in val[] at its IDs) */
    viewBytes(pw) {
      if (pw !== D.pwLfo3) return this.b.slice(O.view + D.viewBytes * pw, O.view + D.viewBytes * (pw + 1));
      const w = new Uint8Array(D.viewBytes);
      D.w5.forEach((id, i) => {
        const at = i < 7 ? 2 * i : 2 * i + 2;
        w[at] = this.b[O.val + 2 * id];
        w[at + 1] = this.b[O.val + 2 * id + 1];
      });
      return w;
    }
    setViewBytes(pw, w) {
      if (pw !== D.pwLfo3) { this.b.set(w, O.view + D.viewBytes * pw); return; }
      D.w5.forEach((id, i) => {
        const at = i < 7 ? 2 * i : 2 * i + 2;
        this.b[O.val + 2 * id] = w[at];
        this.b[O.val + 2 * id + 1] = w[at + 1];
      });
    }
    view(pw) { return View.from(this.viewBytes(pw)); }
    setView(pw, v) { this.setViewBytes(pw, v.bytes()); }
    row(i) {
      const o = O.mtx + 3 * i, b0 = this.b[o];
      return {src: b0 & 31, dst: (b0 >> 5) << 8 | this.b[o + 1], depth: (this.b[o + 2] << 24) >> 24};
    }
    setRow(i, r) {
      const o = O.mtx + 3 * i;
      this.b[o] = (r.src & 31) | ((r.dst >> 8) & 7) << 5;
      this.b[o + 1] = r.dst & 255;
      this.b[o + 2] = r.depth & 255;
    }
    get rec() { return this.b.slice(O.rec, O.rec + 2 * D.nsteps); }
    set rec(r) { this.b.set(r, O.rec); }
    /* a step of a FRACTAL sequence: {note, vel}; a DRUMS track's step: 0 off, 1 hit, 2 accent */
    step(i) { return {note: this.b[O.rec + 2 * i], vel: this.b[O.rec + 2 * i + 1]}; }
    setStep(i, note, vel) { this.b[O.rec + 2 * i] = note; this.b[O.rec + 2 * i + 1] = note >= 3 ? vel : 0; }
    drum(tr, i) { const k = tr * 32 + i; return (this.b[O.rec + (k >> 2)] >> ((k & 3) * 2)) & 3; }
    setDrum(tr, i, v) {
      const k = tr * 32 + i, o = O.rec + (k >> 2), sh = (k & 3) * 2;
      this.b[o] = (this.b[o] & ~(3 << sh)) | (v & 3) << sh;
    }
  }

  /* a fractal window (fr_view_t): x (Q32 of the period), y, zoom (1/16 octave), morph, morph2, func, edge, detail */
  class View {
    static from(b) {
      const v = new View(), dv = new DataView(b.buffer, b.byteOffset, 20);
      v.raw = new Uint8Array(b);
      v.x = dv.getUint32(0, true);
      v.y = dv.getFloat32(4, true);
      v.zoom = dv.getInt16(8, true);
      v.morph = dv.getUint16(10, true);
      v.morph2 = dv.getUint16(12, true);
      v.rsv2 = dv.getUint16(14, true);
      v.func = b[16];
      v.edge = b[17];
      v.detail = b[18];
      v.rsv = b[19];
      return v;
    }
    bytes() {
      const b = new Uint8Array(20), dv = new DataView(b.buffer);
      if (this.func === D.sketch) b.set(this.raw.slice(0, 16));   /* (ETCHSKETCH: the drawing in the first 16) */
      else {
        dv.setUint32(0, this.x >>> 0, true);
        dv.setFloat32(4, this.y, true);
        dv.setInt16(8, this.zoom, true);
        dv.setUint16(10, this.morph, true);
        dv.setUint16(12, this.morph2, true);
        dv.setUint16(14, this.rsv2, true);
      }
      b[16] = this.func;
      b[17] = this.edge;
      b[18] = this.detail;
      b[19] = this.rsv;
      return b;
    }
    skGet(i) { const b = this.raw[i >> 1]; return i & 1 ? b >> 4 : b & 15; }
    skSet(i, lv) {
      lv = Math.max(0, Math.min(15, lv));
      const o = i >> 1;
      this.raw[o] = i & 1 ? (this.raw[o] & 15) | lv << 4 : (this.raw[o] & 0xf0) | lv;
    }
  }

  /* ------------------------------------------------------------------ messages to the FM-1 */
  const M = {
    hello: () => frame(C.HELLO, []),
    get: (s, n) => frame(C.GET, [s, n]),
    bulk: (s) => frame(C.BULK, [s]),
    names: (s) => frame(C.NAMES_GET, [s]),
    globals: () => frame(C.GLOBALS_GET, []),
    set: (s, id, v) => frame(C.SET, [s, ...i14(id), ...v21(v)]),
    view: (s, pw, b20) => frame(C.VIEW, [s, pw, ...pack7(b20)]),
    row: (s, i, r) => frame(C.ROW, [s, i, r.src, ...i14(r.dst), ...i14(r.depth + 100)]),
    name: (s, str) => {
      const t = String(str).toUpperCase().padEnd(D.nameMax, " ").slice(0, D.nameMax);
      return frame(C.NAME, [s, ...Array.from(t, (c) => c.charCodeAt(0))]);
    },
    steps: (s, rec) => frame(C.STEPS, [s, ...pack7(rec)]),
    func: (s, pw, f) => frame(C.FUNC, [s, pw, f]),   /* a window's function, with its defaults, as K1 turns it */
    /* (Appendix Q) op 0 stop slot s's sequence, 1 play it, 2 every slot's from step 1 together, 3 all stopped */
    transport: (s, op) => frame(C.TRANSPORT, [s, op]),
    note: (s, n, vel) => frame(C.NOTE, [s, n, vel]),   /* a key on slot s (KEY LOCK as the FM-1's keys); vel 0 off */
    pc: (ch, n) => new Uint8Array([0xc0 | (ch & 15), n & 127]),
    randomize: (s, undo) => frame(C.RANDOMIZE, [s, undo ? 1 : 0]),   /* the FM-1's RANDOMIZE (long SEL); undo in 3 s */
    load: (s, n) => frame(C.LOAD, [s, n]),
    store: (s, n) => frame(C.STORE, [s, n]),
    perf: (mode) => frame(C.PERF_GET, [mode]),   /* (Appendix W) 0 stop, 1 one report, 2 one a second */
    /* a preset as its two DUMP frames: slot s's preset n (1..32), or its working copy (n 0) */
    dump: (s, n, bytes) => [0, 1].map((k) => frame(C.DUMP, [s, n, k, 2, ...pack7(bytes.slice(PART * k, PART * (k + 1)))])),
  };

  /* a value's text as the FM-1's screen shows it */
  const texts = D.texts.map((t) => t.split("\u001f"));
  function valueText(id, v) {
    const r = D.params[id], t = texts[r.t];
    return t && v >= r.lo && v <= r.hi ? t[v - r.lo] : String(v);
  }
  function engineIndex(e) { return e === D.drums ? 1 : 0; }

  const api = {D, C, ERR, ALL, STAGES, PARTS, PART, pack7, unpack7, packedLen, frame, parse, splitFrames, Assembler, Preset, View, M,
               valueText, engineIndex, fnv};
  if (typeof module !== "undefined") module.exports = api;
  else root.Fractal = api;
})(typeof window !== "undefined" ? window : this);
