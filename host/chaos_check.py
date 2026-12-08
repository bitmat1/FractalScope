#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Checks on 17_chaos's recordings (docs/PLAN-V2.md Appendix G): CHAOS's pitch at low CHAOS, a period doubling an
octave down, LFO1 sweeping CHAOS without a gap, every corner of CHAOS, SHAPE and TEXTURE sounding."""
import sys, wave
import numpy as np

SR = 44100

def load(path):
    with wave.open(path) as w:
        x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(float).reshape(-1, 2)
    return x.mean(axis=1) / 32768.0

def spectrum(x, a, b, pad=8):
    seg = x[int(a * SR):int(b * SR)]
    n = len(seg)
    return np.fft.rfftfreq(pad * n, 1 / SR), np.abs(np.fft.rfft(seg * np.hanning(n), pad * n))

def peak(fr, sp, f, width):
    near = np.abs(fr - f) < width
    i = np.argmax(sp[near])
    return fr[near][i], sp[near][i]

def db(x):
    return 20 * np.log10(x + 1e-12)

d = sys.argv[1]
fails = 0
def report(name, ok, text):
    global fails
    fails += not ok
    print(f"  {name:14s} {text}  {'ok' if ok else 'FAIL'}")

C4 = 261.6256
for name, f0 in [("ch_c3", C4 / 2), ("ch_c4", C4), ("ch_a4", 440.0), ("ch_c6", C4 * 4)]:
    fr, sp = spectrum(load(f"{d}/{name}.wav"), 0.4, 1.1)
    cents = 1200 * np.log2(peak(fr, sp, f0, f0 * 0.06)[0] / f0)
    report(name, abs(cents) < 10, f"f0 {f0:7.1f} Hz  pitch {cents:+5.1f} cents")

def sub(name):                           # the sub-octave's level against the fundamental, dB
    fr, sp = spectrum(load(f"{d}/{name}.wav"), 0.4, 1.1)
    return db(peak(fr, sp, C4 / 2, C4 * 0.04)[1]) - db(peak(fr, sp, C4, C4 * 0.04)[1])
s1, s2 = sub("ch_c4"), sub("ch_double")
report("ch_double", s2 > -20 and s1 < -35, f"sub-octave {s2:+6.1f} dB (period 1: {s1:+6.1f} dB)")

x = load(f"{d}/ch_sweep.wav")
lv = [np.sqrt(np.mean(x[i:i + 2205] ** 2)) for i in range(int(0.1 * SR), int(4.9 * SR), 2205)]
report("ch_sweep", min(lv) > 0.01 and np.all(np.isfinite(x)), f"quietest 50 ms {min(lv):.4f} rms over 4.8 s")

for name in ["ch_r0", "ch_r1", "ch_r1_c7", "ch_s0", "ch_s1", "ch_t0", "ch_t1"]:
    x = load(f"{d}/{name}.wav")
    r = np.sqrt(np.mean(x[int(0.1 * SR):int(0.4 * SR)] ** 2))
    fr, sp = spectrum(x, 0.1, 0.4)
    lo = fr < 2000
    share = np.sum(sp[lo] ** 2) / np.sum(sp ** 2)
    report(name, r > 0.006 and np.all(np.isfinite(x)), f"rms {r:.4f}  below 2 kHz {100 * share:4.1f} %")

print("FAILED" if fails else "OK")
sys.exit(1 if fails else 0)
