#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Checks on 9_fx's and 10_matrix's recordings: the filter types, the delay's repeats and the chorus's stereo (9_fx);
vibrato from a matrix row, none when it is turned off, and ENV2 moving the cutoff (10_matrix)."""
import sys, wave
import numpy as np

SR = 44100

def load(path):
    with wave.open(path) as w:
        return np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(float).reshape(-1, 2) / 32768.0

def mono(x):
    return x.mean(axis=1)

def harmonics(x, f0, t0=0.3, t1=0.9, n=16):
    """the amplitude (dB) of harmonics 1..n in the held part"""
    seg = x[int(t0 * SR):int(t1 * SR)]
    seg = seg * np.hanning(len(seg))
    spec = np.abs(np.fft.rfft(seg))
    freqs = np.fft.rfftfreq(len(seg), 1 / SR)
    out = []
    for k in range(1, n + 1):
        near = np.abs(freqs - k * f0) < f0 * 0.2
        out.append(20 * np.log10(spec[near].max() + 1e-12))
    return np.array(out)

def pitch_track(x, f0, t0=0.2, t1=1.9):
    """the pitch (semitones from f0) in 50 ms steps, from the spectral peak near f0, refined"""
    n, hop, out = 4096, 2205, []
    for a in range(int(t0 * SR), int(t1 * SR) - n, hop):
        seg = x[a:a + n] * np.hanning(n)
        spec = np.abs(np.fft.rfft(seg, 8 * n))
        freqs = np.fft.rfftfreq(8 * n, 1 / SR)
        near = (freqs > f0 * 0.75) & (freqs < f0 * 1.33)
        out.append(12 * np.log2(freqs[near][np.argmax(spec[near])] / f0))
    return np.array(out)

def bright(x, t0, t1):
    """the energy above 1 kHz against the whole, dB"""
    seg = x[int(t0 * SR):int(t1 * SR)] * np.hanning(int(t1 * SR) - int(t0 * SR))
    spec = np.abs(np.fft.rfft(seg)) ** 2
    freqs = np.fft.rfftfreq(len(seg), 1 / SR)
    return 10 * np.log10(spec[freqs > 1000].sum() / (spec.sum() + 1e-20) + 1e-20)

fails = 0
def report(name, ok, text):
    global fails
    fails += not ok
    print(f"  {name:18s} {text}  {'ok' if ok else 'FAIL'}")

A3 = 220.0
fx, mx = sys.argv[1], sys.argv[2]
byp = harmonics(mono(load(f"{fx}/fx_bypass.wav")), A3)
notch = harmonics(mono(load(f"{fx}/fx_notch.wav")), A3) - byp
report("filter_notch", notch[3] < -15 and abs(notch[0]) < 4 and abs(notch[15]) < 4,
       f"4th harmonic {notch[3]:+6.1f} dB, 1st {notch[0]:+5.1f} dB, 16th {notch[15]:+5.1f} dB")
high = harmonics(mono(load(f"{fx}/fx_high.wav")), A3) - byp
report("filter_high", high[0] < -15 and abs(high[7]) < 4,
       f"1st harmonic {high[0]:+6.1f} dB, 8th {high[7]:+5.1f} dB")
def corr(name):                          # how alike L and R are, 1 = the same but for gain (the voices alone are
    x = load(f"{fx}/{name}.wav")[int(0.3 * SR):int(0.9 * SR)]   # spread +-0.25, v1's: scaled copies)
    c = np.dot(x[:, 0], x[:, 1]) / (np.linalg.norm(x[:, 0]) * np.linalg.norm(x[:, 1]) + 1e-20)
    return c, np.isfinite(x).all()
c0, _ = corr("fx_bypass")
for name in ("fx_chorus", "fx_flanger"):
    c1, fin = corr(name)
    want = 0.99 if name == "fx_chorus" else 0.9999   # the chorus's taps differ between L and R
    report(name, c0 > 0.9999 and c1 < want and fin, f"L/R correlation {c1:.4f} (no chorus {c0:.6f})")
x = mono(load(f"{fx}/fx_delay.wav"))   # a 167 ms note, then repeats every 500 ms
env = np.array([np.sqrt(np.mean(x[a:a + 2205] ** 2)) for a in range(0, len(x) - 2205, 2205)])
gap, echo = env[int(0.40 / 0.05):int(0.45 / 0.05)].mean(), env[int(0.52 / 0.05):int(0.62 / 0.05)].max()
report("delay_repeat", echo > 3 * gap, f"before {gap:.4f}, the repeat {echo:.4f}")

none = pitch_track(mono(load(f"{mx}/mtx_none.wav")), A3)
vib = pitch_track(mono(load(f"{mx}/mtx_vib.wav")), A3)
zero = pitch_track(mono(load(f"{mx}/mtx_vib_zero.wav")), A3, 0.05, 1.7)
off = pitch_track(mono(load(f"{mx}/mtx_off.wav")), A3)
rng = lambda t: t.max() - t.min()
report("no_rows", rng(none) < 0.15, f"pitch range {rng(none):.2f} semitones")
report("lfo_vibrato", rng(vib) > 1.5, f"pitch range {rng(vib):.2f} semitones (row: 2.4 each way)")
report("depth_by_row", rng(zero) < 0.15, f"pitch range {rng(zero):.2f} semitones (row 1's depth 0)")
report("rows_off", rng(off) < 0.15, f"pitch range {rng(off):.2f} semitones")
x = mono(load(f"{mx}/mtx_env2.wav"))
b0, b1 = bright(x, 0.01, 0.11), bright(x, 1.2, 1.8)
report("env2_cutoff", b0 > b1 + 10, f"energy above 1 kHz at the start {b0:+6.1f} dB, later {b1:+6.1f} dB")
x = load(f"{mx}/mtx_x.wav")
jump = np.abs(np.diff(mono(x))).max()
report("x_by_lfo", np.isfinite(x).all() and jump < 0.2, f"largest step {jump:.3f}")
# no zipper: each period against the last (the note is A3, 220 Hz). A window that jumps at the frame rate makes a
# step every 60th of a second (v2 before the gliding table fade: largest +1.4 dB, its 60 Hz part 14 x the median);
# a window that glides changes a little in every period instead
x, P = mono(x), SR / 220.0
n = np.arange(int(0.3 * SR), int(1.9 * SR))
r = x[n] - np.interp(n - P, np.arange(len(x)), x)
hop = int(round(P))
e = np.array([np.sqrt(np.mean(r[i:i + hop] ** 2)) for i in range(0, len(r) - hop, hop)])
top = 20 * np.log10(e.max() / np.sqrt(np.mean(x[n] ** 2)))
E, f = np.abs(np.fft.rfft(e - e.mean())), np.fft.rfftfreq(len(e), 1 / 220.0)
fr = E[(f > 55) & (f < 65)].max() / np.median(E[(f > 5) & (f < 110)])
report("x_no_zipper", top < -3.0 and fr < 5.0, f"largest change in a period {top:+5.1f} dB, frame-rate part {fr:4.1f} x")
print("OK" if not fails else "FAILED")
sys.exit(1 if fails else 0)
