/* SPDX-License-Identifier: MPL-2.0 */
/* (Appendix P) the web editor's codec (web/editor/fractal.js) against the firmware's own SysEx, from 34_sysex:
 *   node host/sysex_check.js build/host/34_sysex
 * all.syx (the BULK of every slot): 128 presets in 256 DUMP frames and an END, each preset's CRC good, slot 4's
 * DRUMS and slots 1-3's FRACTAL, and every preset made into frames again byte for byte; work.syx and p20.syx: the
 * same; a preset changed (a value, a window, a row, a step, the name) and sealed reads back as changed. */
"use strict";
const fs = require("fs");
const path = require("path");
const F = require(path.join(__dirname, "..", "web", "editor", "fractal.js"));
const dir = process.argv[2];
let fails = 0;
function check(ok, what) {
  if (!ok) { console.log("FAIL " + what); fails++; }
}
function read(name) { return new Uint8Array(fs.readFileSync(path.join(dir, name))); }
function same(a, b) { return a.length === b.length && a.every((x, i) => x === b[i]); }

const frames = F.splitFrames(read("all.syx"));
check(frames.length === 257, "all.syx: 257 frames, not " + frames.length);
const asm = F.Assembler();
const got = [];
let end = null;
for (const f of frames) {
  const m = F.parse(f);
  check(m !== null, "a frame parses");
  if (!m) continue;
  if (m.cmd === F.C.END) end = m;
  const p = asm(m);
  if (p) {
    const pr = new F.Preset(p.bytes);
    check(pr.ok(), `slot ${p.slot + 1} preset ${p.n}: magic, version and CRC`);
    check(pr.engine === F.D.slotEngine[p.slot], `slot ${p.slot + 1} preset ${p.n}: its slot's engine`);
    check(pr.name.length > 0, `slot ${p.slot + 1} preset ${p.n}: a name`);
    const again = F.M.dump(p.slot, p.n, pr.b);
    const at = frames.indexOf(f);
    check(same(again[0], frames[at - 1]) && same(again[1], f), `slot ${p.slot + 1} preset ${p.n}: the same frames again`);
    got.push(p);
  }
}
check(got.length === 128, "128 presets, not " + got.length);
check(end && end.count === 128, "END says 128");
for (const name of ["work.syx", "p20.syx", "drums.syx", "sound.syx"]) {
  const a = F.Assembler();
  let p = null;
  for (const f of F.splitFrames(read(name))) p = a(F.parse(f)) || p;
  check(p && new F.Preset(p.bytes).ok(), name + ": a good preset");
}
{   /* p20: the SYSEX TEST sound the script made: LEVEL 55, OSC1 a TRIANGLE, row 3 LFO1 -> CUTOFF +40 %, step 1 C4 */
  const a = F.Assembler();
  let p = null;
  for (const f of F.splitFrames(read("p20.syx"))) p = a(F.parse(f)) || p;
  const pr = new F.Preset(p.bytes);
  check(pr.name === "SYSEX TEST", "p20 name " + pr.name);
  check(pr.get(46) === 55, "p20 LEVEL " + pr.get(46));
  check(pr.view(0).func === 9, "p20 OSC1 function " + pr.view(0).func);
  const r = pr.row(2);
  check(r.src === 3 && r.dst === 4 && r.depth === 40, "p20 row 3 " + JSON.stringify(r));
  check(pr.step(0).note === 60, "p20 step 1 " + pr.step(0).note);
  check(F.valueText(46, 55) === "55%", "LEVEL 55's text " + F.valueText(46, 55));
  /* changed here, sealed, read back */
  const q = pr.clone();
  q.set(46, 12);
  const v = q.view(8);
  v.zoom = 32;
  q.setView(8, v);
  q.setRow(5, {src: 13, dst: 4, depth: -77});
  q.setStep(3, 64, 90);
  q.name = "Changed!";
  q.seal();
  const q2 = new F.Preset(q.b);
  check(q2.ok() && q2.get(46) === 12 && q2.view(8).zoom === 32 && q2.row(5).depth === -77 && q2.row(5).src === 13 &&
        q2.step(3).note === 64 && q2.name === "CHANGED!", "a preset changed and sealed reads back");
  check(pr.view(8).func === new F.Preset(pr.b).view(8).func, "LFO3's window from val[]");
}
{   /* NAMES and GLOBALS from names.syx; INFO */
  const [nm, gl] = F.splitFrames(read("names.syx")).map(F.parse);
  check(nm && nm.cmd === F.C.NAMES && nm.names.length === 32 && nm.names[19] === "SYSEX TEST", "NAMES: preset 20");
  check(gl && gl.cmd === F.C.GLOBALS && gl.values[29] === 133, "GLOBALS: TEMPO 133");
  const info = F.parse(F.splitFrames(read("info.syx"))[0]);
  check(info && info.cmd === F.C.INFO && info.preVersion === F.D.preVersion && info.presetSize === F.D.presetSize &&
        info.nslots === 4 && info.slots[3].engine === F.D.drums, "INFO");
}
console.log(fails ? `sysex_check: ${fails} failed` : "sysex_check: ok (128 presets, the codec matches the firmware)");
process.exit(fails ? 1 : 0);
