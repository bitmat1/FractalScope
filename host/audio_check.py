#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Checks on 4_audio's recordings: each note's pitch, and how much energy lies off the harmonic series (aliasing)."""
import sys, wave
import numpy as np

def load(path):
    with wave.open(path) as w:
        x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(float).reshape(-1, 2)
    return x.mean(axis=1) / 32768.0

def analyse(path, f0):
    x = load(path)
    seg = x[int(0.3 * 44100):int(0.9 * 44100)]          # the held part
    seg = seg * np.hanning(len(seg))
    spec = np.abs(np.fft.rfft(seg)) ** 2
    freqs = np.fft.rfftfreq(len(seg), 1 / 44100)
    # pitch: the strongest peak near f0's harmonics, refined
    harm = np.zeros_like(spec, dtype=bool)
    for k in range(1, int(22050 / f0) + 1):
        harm |= np.abs(freqs - k * f0) < max(8.0, f0 * 0.012)
    near = np.abs(freqs - f0) < f0 * 0.06
    fpk = freqs[near][np.argmax(spec[near])]
    cents = 1200 * np.log2(fpk / f0)
    total = spec[freqs > 20].sum()
    off = spec[(~harm) & (freqs > 20)].sum()
    return cents, 10 * np.log10(off / total + 1e-20)

fails = 0
for name, note in [("pitch_c4", 60), ("pitch_a4", 69), ("mid_g6", 91), ("high_g8", 115), ("high_takagi_wrap", 115)]:
    f0 = 440.0 * 2 ** ((note - 69) / 12)
    cents, off_db = analyse(f"{sys.argv[1]}/{name}.wav", f0)
    ok = abs(cents) < 10 and off_db < -30
    fails += not ok
    print(f"  {name:18s} f0 {f0:8.1f} Hz  pitch {cents:+6.1f} cents  off-harmonic energy {off_db:6.1f} dB  {'ok' if ok else 'FAIL'}")
print("OK" if not fails else "FAILED")
sys.exit(1 if fails else 0)
