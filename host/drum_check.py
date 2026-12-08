#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Checks on 18_drums's recordings (docs/PLAN-V2.md section 8.6): each drum sounds and dies away, the kick low and the
hats high, every drum its own sound, the closed hat cutting the open one off, and Appendix F's SWEEP, SNAP, BEND,
NOISE, ATTACK and VELO each changing the kick as they should."""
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

# Appendix F's sound controls, each on the kick against dr_0 (the kick as the kit has it)
def peak_db(x):
    return 20 * np.log10(env(x).max())

def early(x, a_ms, b_ms):               # rms between a and b ms after the hit starts, dB
    i0 = int(np.argmax(np.abs(x) > 1e-4))
    seg = x[i0 + int(a_ms * SR / 1000):i0 + int(b_ms * SR / 1000)]
    return 20 * np.log10(np.sqrt(np.mean(seg ** 2)) + 1e-9)

def high(x, ms=6):                      # energy above 2 kHz in the hit's first ms, dB
    i0 = int(np.argmax(np.abs(x) > 1e-4))
    seg = x[i0:i0 + int(ms * SR / 1000)]
    sp = np.abs(np.fft.rfft(seg, 4096)) ** 2
    fr = np.fft.rfftfreq(4096, 1 / SR)
    return 10 * np.log10(np.sum(sp[fr > 2000]) + 1e-12)

def head_centroid(x, n=2048):           # the spectrum's centre over the hit's first n samples
    i0 = int(np.argmax(np.abs(x) > 1e-4))
    return centroid(x[i0:i0 + n])

k0 = load(f"{d}/dr_0.wav")
sw = load(f"{d}/dr_sweep.wav")
def crossings(x, a_ms, b_ms):           # zero crossings a..b ms after the hit starts (past the beater's click)
    i0 = int(np.argmax(np.abs(x) > 1e-4))
    seg = x[i0 + int(a_ms * SR / 1000):i0 + int(b_ms * SR / 1000)]
    return int(np.sum(np.signbit(seg[1:]) != np.signbit(seg[:-1])))

report("sweep", crossings(sw, 5, 25) > 1.3 * crossings(k0, 5, 25),
       f"SWEEP +50: {crossings(sw, 5, 25)} zero crossings 5-25 ms after the hit (as the kit: {crossings(k0, 5, 25)})")
sn = load(f"{d}/dr_snap.wav")
report("snap", high(sn) > high(k0) + 6, f"SNAP 100: above 2 kHz at the hit {high(sn) - high(k0):+5.1f} dB")
bd = load(f"{d}/dr_bend.wav")
c0, cb = centroid(k0[int(0.02 * SR):int(0.08 * SR)]), centroid(bd[int(0.02 * SR):int(0.08 * SR)])
report("bend", cb < c0, f"BEND -40: 20-80 ms centre {cb:5.0f} Hz (as the kit: {c0:5.0f} Hz), the fall quicker")
nz = load(f"{d}/dr_noise.wav")
report("noise", head_centroid(nz, 8192) > 1.5 * head_centroid(k0, 8192),
       f"NOISE +50: centre {head_centroid(nz, 8192):6.0f} Hz (as the kit: {head_centroid(k0, 8192):6.0f} Hz)")
at = load(f"{d}/dr_attack.wav")
report("attack", early(at, 0, 4) < early(k0, 0, 4) - 10,
       f"ATTACK 100: the first 4 ms {early(at, 0, 4) - early(k0, 0, 4):+5.1f} dB")
v100, v0lo, v0hi = (peak_db(load(f"{d}/dr_{n}.wav")) for n in ("v100_lo", "v0_lo", "v0_hi"))
report("velo", abs(v0lo - v0hi) < 1.0 and v100 < v0hi - 4,
       f"VELO 0: velocity 30 {v0lo - v0hi:+4.1f} dB from 120; VELO 100: 30 at {v100 - v0hi:+5.1f} dB")

print("FAILED" if fails else "OK")
sys.exit(1 if fails else 0)
