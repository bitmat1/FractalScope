#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Checks on 28_reverb's recordings (docs/PLAN-V2.md Appendix M.5, v3.1 Appendix Y): the tail's T60 follows SIZE
(within 30 % at 1, 2 and 4 s), TONE 0 makes it darker than TONE 100 (the spectral centroid), a reverb listed but off
leaves the note dry, slot 2's own reverb works, and a mono note gives a stereo tail (L and R correlation below 0.9)."""
import sys, wave
import numpy as np

SR = 44100
fails = 0

def load(path):
    with wave.open(path) as w:
        return np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(float).reshape(-1, 2) / 32768.0

def db(v):
    return 10 * np.log10(v + 1e-20)

def report(name, ok, text):
    global fails
    fails += 0 if ok else 1
    print(f"  {name:12s} {text}  {'ok' if ok else 'FAIL'}")

def t60(x, dry):
    """the tail's T60 from its energy decay (Schroeder), fitted from -5 to -25 dB, after the dry note has gone"""
    m = x.mean(axis=1)
    d = dry.mean(axis=1)
    n = min(len(m), len(d))
    e = np.abs(m[:n]) ** 2
    end = np.nonzero(np.abs(d[:n]) > 1e-4)[0]
    start = (end[-1] if len(end) else 0) + int(0.02 * SR)
    sch = np.cumsum(e[start:][::-1])[::-1]
    sch = db(sch / sch[0])
    a, b = np.argmax(sch < -5), np.argmax(sch < -25)
    if b <= a:
        return 0.0
    slope = (sch[b] - sch[a]) / ((b - a) / SR)       # dB a second
    return -60.0 / slope

def centroid(x, t0=0.6, t1=1.6):
    seg = x[int(t0 * SR):int(t1 * SR)].mean(axis=1)
    sp = np.abs(np.fft.rfft(seg * np.hanning(len(seg))))
    fr = np.fft.rfftfreq(len(seg), 1 / SR)
    k = fr < 8000.0                                  # (the reverb runs at 22.05 kHz: above, its faint images)
    return float((sp[k] * fr[k]).sum() / (sp[k].sum() + 1e-12))

def tail_db(x, t0=0.6, t1=1.6):
    seg = x[int(t0 * SR):int(t1 * SR)]
    return 10 * np.log10(np.mean(seg ** 2) + 1e-20)

d = sys.argv[1]
dry = load(f"{d}/rv_dry.wav")
note = 10 * np.log10(np.mean(dry[:int(0.1 * SR)] ** 2) + 1e-20)
report("dry", tail_db(dry) < note - 60, f"OFF: 0.6-1.6 s {tail_db(dry):6.1f} dB (the note {note:6.1f} dB)")
for size, f in ((1.0, "rv_s1"), (2.0, "rv_s2"), (4.0, "rv_s4")):
    x = load(f"{d}/{f}.wav")
    t = t60(x, dry)
    report(f"size {size:.0f}", abs(t - size) < 0.3 * size, f"SIZE {size:.1f} s: T60 {t:5.2f} s, the tail at 0.6-1.6 s {tail_db(x):6.1f} dB")
dk, br = load(f"{d}/rv_dark.wav"), load(f"{d}/rv_bright.wav")
cd, cb = centroid(dk, 0.4, 0.8), centroid(br, 0.4, 0.8)   # (v3.1: the slot's shorter reverb is under the WAV's floor later)
report("tone", cd < 0.8 * cb, f"TONE 0: centroid {cd:6.0f} Hz, TONE 100: {cb:6.0f} Hz")
s2 = load(f"{d}/rv_slot2.wav")
report("slot 2", tail_db(s2) > tail_db(dry) + 30, f"slot 2's own: the tail {tail_db(s2):6.1f} dB")
x = load(f"{d}/rv_s2.wav")
seg = x[int(0.6 * SR):int(1.6 * SR)]
c = float(np.corrcoef(seg[:, 0], seg[:, 1])[0, 1])
report("stereo", c < 0.9, f"the tail's L/R correlation {c:5.2f}")
print("FAILED" if fails else "OK")
sys.exit(1 if fails else 0)
