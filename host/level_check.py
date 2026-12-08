#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Checks on 19_together's recordings (docs/PLAN-V2.md section 13, P7e's host side): each slot alone (slots 1-3 INIT
with OSC1 a fractal, STRING and CHAOS; DRUMS its first kit) within 6 dB of the others' middle (STRING on INIT: 10 dB
below, as a pluck dies away under a held chord; its peak is the velocity's) (its loudest 250 ms: a C major chord held, or plucked for STRING; DRUMS its kit's
beat), and all four together finite and below clipping."""
import sys, wave
import numpy as np

SR = 44100

def load(path):
    with wave.open(path) as w:
        x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(float).reshape(-1, 2)
    return x.mean(axis=1) / 32768.0

def rms_db(x, a, b):
    seg = x[int(a * SR):int(b * SR)]
    return 20 * np.log10(np.sqrt(np.mean(seg ** 2)) + 1e-12)

d = sys.argv[1]
fails = 0
def report(name, ok, text):
    global fails
    fails += not ok
    print(f"  {name:12s} {text}  {'ok' if ok else 'FAIL'}")

def loudest(x):
    return max(rms_db(x, a, a + 0.25) for a in np.arange(0.0, 1.4, 0.05))
lv = {n: loudest(load(f"{d}/lv_{n}.wav")) for n in ["fractal", "string", "chaos", "drums"]}
mid = float(np.median(list(lv.values())))
LOW = {"string": 10.0}                   # how far below the middle each may sit (the others: 6 dB)
for n, v in lv.items():
    report(f"lv_{n}", -LOW.get(n, 6.0) < v - mid < 6.0, f"{v:6.1f} dB rms, loudest 250 ms ({v - mid:+5.1f} dB from the middle)")
x = load(f"{d}/together.wav")
pk = float(np.max(np.abs(x)))
report("together", np.all(np.isfinite(x)) and pk < 0.95, f"peak {pk:.3f}, {rms_db(x, 0.2, 4.0):6.1f} dB rms")

print("FAILED" if fails else "OK")
sys.exit(1 if fails else 0)
