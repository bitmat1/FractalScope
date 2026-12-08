#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Checks on 21_extras's recordings (docs/PLAN-V2.md Appendix H): DIST's three types change the harmonics (within 6 dB
of the dry's loudness) and MIX 0 is dry; COMP brings a soft note up towards a loud one; PAN hard left with the jack in
is the left channel only; the SPEAKER's MONO is the same on both channels and MONO INV the right inverted; a delay's
tail goes on after the note (the render does not skip a slot whose effects still ring)."""
import sys, wave
import numpy as np

SR = 44100
C4 = 261.63

def load(path):
    with wave.open(path) as w:
        return np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(float).reshape(-1, 2) / 32768.0

def rms(x):
    return float(np.sqrt(np.mean(x ** 2)) + 1e-12)

def db(v):
    return 20 * np.log10(v + 1e-12)

def profile(x, t0=0.3, t1=0.9, n=40):
    """harmonics 1..n of C4 (dB from the loudest) in the held part"""
    seg = x[int(t0 * SR):int(t1 * SR)].mean(axis=1)
    sp = np.abs(np.fft.rfft(seg * np.hanning(len(seg))))
    fr = np.fft.rfftfreq(len(seg), 1 / SR)
    h = np.array([sp[np.abs(fr - k * C4) < C4 * 0.3].max() for k in range(1, n + 1)])
    return db(h / h.max())

def change(a, b):
    """how far b's harmonic profile is from a's: the mean difference (dB) of the harmonics above -60 dB in either"""
    keep = (a > -60) | (b > -60)
    return float(np.mean(np.abs(np.maximum(a, -60) - np.maximum(b, -60))[keep]))

d = sys.argv[1]
fails = 0
def report(name, ok, text):
    global fails
    fails += not ok
    print(f"  {name:12s} {text}  {'ok' if ok else 'FAIL'}")

dry = load(f"{d}/x_dry.wav")
p0 = profile(dry)
for n in ["fuzz", "fold", "crush"]:
    x = load(f"{d}/x_{n}.wav")
    c = change(p0, profile(x))
    report(f"x_{n}", c > 4.0 and abs(db(rms(x) / rms(dry))) < 6.0 and np.all(np.isfinite(x)),
           f"harmonics {c:5.1f} dB from the dry's on average, rms {rms(x):.3f} (dry {rms(dry):.3f})")
x = load(f"{d}/x_distmix0.wav")
c = change(p0, profile(x))
report("x_distmix0", c < 1.0, f"MIX 0: harmonics {c:5.1f} dB from the dry's on average")

def two_notes(x):
    """the loud note's and the soft note's levels (dB): the first 0.6 s and the 1.0 .. 1.6 s"""
    m = x.mean(axis=1)
    return db(rms(m[int(0.1 * SR):int(0.6 * SR)])), db(rms(m[int(1.1 * SR):int(1.6 * SR)]))
l0, s0 = two_notes(load(f"{d}/x_vel_dry.wav"))
l1, s1 = two_notes(load(f"{d}/x_vel_comp.wav"))
report("x_comp", (l1 - s1) < (l0 - s0) - 3.0,
       f"loud - soft: {l0 - s0:5.1f} dB dry, {l1 - s1:5.1f} dB compressed")

x = load(f"{d}/x_left.wav")
lr = db(rms(x[:, 1])) - db(rms(x[:, 0]))
report("x_left", lr < -30.0, f"PAN -50 (the jack in): right {lr:6.1f} dB from left")
x = load(f"{d}/x_mono.wav")
report("x_mono", np.max(np.abs(x[:, 0] - x[:, 1])) < 2.0 / 32768 and rms(x) > 0.005,
       f"MONO: |L - R| at most {np.max(np.abs(x[:, 0] - x[:, 1])) * 32768:.0f} lsb")
x = load(f"{d}/x_monoinv.wav")
report("x_monoinv", np.max(np.abs(x[:, 0] + x[:, 1])) < 2.0 / 32768 and rms(x) > 0.005,
       f"MONO INV: |L + R| at most {np.max(np.abs(x[:, 0] + x[:, 1])) * 32768:.0f} lsb")

x = load(f"{d}/x_tail.wav").mean(axis=1)
note = db(rms(x[:int(0.15 * SR)]))
tail = [db(rms(x[int(a * SR):int((a + 0.25) * SR)])) for a in (1.0, 2.0, 2.6)]
report("x_tail", all(t > note - 40.0 for t in tail),
       "the note " + f"{note:6.1f} dB; its tail at 1.0, 2.0, 2.6 s: " + ", ".join(f"{t:6.1f}" for t in tail) + " dB")

print("FAILED" if fails else "OK")
sys.exit(1 if fails else 0)
