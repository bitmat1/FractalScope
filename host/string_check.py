#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Checks on 16_string's recordings (docs/PLAN-V2.md Appendix G): STRING, an oscillator function, its pitch from C2
to C7, DECAY the same time at C3 and C6, FEED from OSC2 holding a note, POSITION in the middle taking out the even
harmonics, PLUCK changing the tone, and the four oscillators together."""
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

def harmonics(x, f0, a, b, n):          # each harmonic's level, dB
    fr, sp = spectrum(x, a, b)
    return np.array([20 * np.log10(peak(fr, sp, k * f0, f0 * 0.25)[1] + 1e-12) for k in range(1, n + 1)])

def t60(x, f0, a, b):                   # the fundamental's time to -60 dB, from its slope between a and b
    hop, n = 1024, 4096
    t, lv = [], []
    for s in range(int(a * SR), int(b * SR) - n, hop):
        seg = x[s:s + n] * np.hanning(n)
        fr = np.fft.rfftfreq(4 * n, 1 / SR)
        sp = np.abs(np.fft.rfft(seg, 4 * n))
        t.append((s + n / 2) / SR)
        lv.append(20 * np.log10(peak(fr, sp, f0, f0 * 0.2)[1] + 1e-12))
    t, lv = np.array(t), np.array(lv)
    keep = lv > lv.max() - 50.0         # (the int16 line ends in silence some 60 dB down: the slope above it)
    slope = np.polyfit(t[keep], lv[keep], 1)[0]   # dB a second
    return -60.0 / slope if slope < 0 else float("inf")

def rms(x, a, b):
    return np.sqrt(np.mean(x[int(a * SR):int(b * SR)] ** 2)) + 1e-12

d = sys.argv[1]
fails = 0
def report(name, ok, text):
    global fails
    fails += not ok
    print(f"  {name:14s} {text}  {'ok' if ok else 'FAIL'}")

for name, note in [("st_c2", 36), ("st_c4", 60), ("st_a4", 69), ("st_c7", 96)]:
    f0 = 440.0 * 2 ** ((note - 69) / 12)
    fr, sp = spectrum(load(f"{d}/{name}.wav"), 0.1, 0.9)
    cents = 1200 * np.log2(peak(fr, sp, f0, f0 * 0.06)[0] / f0)
    report(name, abs(cents) < 10, f"f0 {f0:7.1f} Hz  pitch {cents:+5.1f} cents")

want = 0.1 * 2 ** (7.644 * 0.6)         # STRING's default DECAY (MORPH 60 %): 2.40 s
for name, note in [("st_dec_c3", 48), ("st_dec_c6", 84)]:
    f0 = 440.0 * 2 ** ((note - 69) / 12)
    t = t60(load(f"{d}/{name}.wav"), f0, 0.15, 1.9)
    report(name, abs(t / want - 1) < 0.2, f"T60 {t:5.2f} s (DECAY {want:4.2f} s)")

x = load(f"{d}/st_feed.wav")
held = 20 * np.log10(rms(x, 1.1, 1.45) / rms(x, 0.3, 0.6))
x0 = load(f"{d}/st_c4.wav")
plucked = 20 * np.log10(rms(x0, 0.7, 0.95) / rms(x0, 0.05, 0.3))
report("st_feed", held > -6 and plucked < -10, f"fed {held:+5.1f} dB over 0.8 s, plucked {plucked:+5.1f} dB")

h = harmonics(load(f"{d}/st_pos_mid.wav"), 261.63, 0.05, 0.5, 8)
even, odd = np.max(h[[1, 3, 5]]), np.max(h[[2, 4, 6]])
report("st_pos_mid", even < odd - 20, f"even harmonics {even - odd:+5.1f} dB below the odd")

ha = harmonics(load(f"{d}/st_fn_a.wav"), 261.63, 0.05, 0.4, 8)
hb = harmonics(load(f"{d}/st_fn_b.wav"), 261.63, 0.05, 0.4, 8)
diff = np.sqrt(np.mean(((ha - ha[0]) - (hb - hb[0])) ** 2))
report("st_pluck", diff > 3, f"the harmonics moved {diff:4.1f} dB (rms)")

x = load(f"{d}/st_four.wav")             # STRING, SAW, CHAOS and a SQUARE feeding it: a clean, steady sum
fr, sp = spectrum(x, 0.1, 0.9)
cents = 1200 * np.log2(peak(fr, sp, 261.63, 261.63 * 0.06)[0] / 261.63)
pk = np.abs(x).max()
report("st_four", np.isfinite(x).all() and 0.01 < pk < 0.9 and abs(cents) < 10,
       f"STRING, SAW, CHAOS and FEED: peak {pk:.3f}, C4 {cents:+5.1f} cents")

print("OK" if not fails else "FAILED")
sys.exit(1 if fails else 0)
