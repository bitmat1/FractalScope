#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Checks on 18_drums's recordings (docs/PLAN-V2.md section 8.6): each drum sounds and dies away, the kick low and the
hats high, every drum its own sound, the closed hat cutting the open one off."""
import sys, wave
import numpy as np

SR = 44100
NAMES = ["KICK", "SNARE", "CLAP", "C-HAT", "O-HAT", "TOM", "PERC", "FRACTAL"]

def load(path):
    with wave.open(path) as w:
        x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(float).reshape(-1, 2)
    return x.mean(axis=1) / 32768.0

def env(x, ms=10):                      # rms in ms windows
    n = int(SR * ms / 1000)
    return np.array([np.sqrt(np.mean(x[i:i + n] ** 2)) + 1e-9 for i in range(0, len(x) - n, n)])

def centroid(x):
    sp = np.abs(np.fft.rfft(x * np.hanning(len(x))))
    fr = np.fft.rfftfreq(len(x), 1 / SR)
    return np.sum(fr * sp) / (np.sum(sp) + 1e-12)

d = sys.argv[1]
fails = 0
def report(name, ok, text):
    global fails
    fails += not ok
    print(f"  {name:10s} {text}  {'ok' if ok else 'FAIL'}")

cents, specs = [], []
for t in range(8):
    x = load(f"{d}/dr_{t}.wav")
    e = env(x)
    k = int(np.argmax(e))
    pk = 20 * np.log10(e[k])
    tail = 20 * np.log10(e[-10:].mean())
    seg = x[int(k * SR / 100):int(k * SR / 100) + 4096]
    c = centroid(seg)
    cents.append(c)
    sp = np.abs(np.fft.rfft(seg * np.hanning(len(seg)), 4096))[:1024]
    specs.append(sp / (np.linalg.norm(sp) + 1e-12))
    ok = pk > -34 and tail < pk - 40 and np.all(np.isfinite(x))
    report(f"dr_{NAMES[t].lower()}", ok, f"peak {pk:6.1f} dB, after 1.4 s {tail - pk:6.1f} dB, centre {c:7.0f} Hz")

report("low_high", cents[0] < 400 and cents[3] > 3000 and cents[4] > 3000,
       f"kick {cents[0]:.0f} Hz, hats {cents[3]:.0f} / {cents[4]:.0f} Hz")
sim = max(float(np.dot(specs[i], specs[j])) for i in range(8) for j in range(i + 1, 8))
report("distinct", sim < 0.95, f"most alike two drums' spectra: {sim:.3f}")

# the choke: the closed hat 133 ms after the open one; from 250 ms, the open hat alone against the choked one
o, c = load(f"{d}/dr_4.wav"), load(f"{d}/dr_choke.wav")
a, b = int(0.25 * SR), int(0.4 * SR)
late_o = 20 * np.log10(np.sqrt(np.mean(o[a:b] ** 2)) + 1e-9)
late_c = 20 * np.log10(np.sqrt(np.mean(c[a:b] ** 2)) + 1e-9)
report("choke", late_c < late_o - 30, f"250-400 ms: open {late_o:6.1f} dB, choked {late_c:6.1f} dB")

print("FAILED" if fails else "OK")
sys.exit(1 if fails else 0)
