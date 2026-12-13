#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Build the host harness and run every script in host/tests/: screenshots (PNG) and recordings (WAV) in build/host/.
#   FM1_BASE=../fm1-base host/run.sh          (FM1_BASE: an fm1-base checkout, for the UI fonts)
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$HERE/.."
OUT="$ROOT/build/host"
FM1_BASE="${FM1_BASE:-$ROOT/../fm1-base}"
CC="${CC:-cc}"
mkdir -p "$OUT/gen"
[ -f "$OUT/gen/host_font.h" ] || python3 "$HERE/gen_font.py" "$FM1_BASE/assets/fonts" "$OUT/gen/host_font.h"
# the app as the device builds it: the unity part (app.c) and the DSP units, -ffp-contract=off like the device
$CC -O2 -std=gnu99 -ffp-contract=off -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Werror \
    -I"$HERE" -I"$OUT/gen" -I"$ROOT/app" -I"$ROOT/app/dsp" \
    -o "$OUT/sim" "$HERE/sim.c" "$ROOT/app/dsp/fractal.c" "$ROOT/app/dsp/music.c" "$ROOT/app/dsp/synth.c" -lm
# the stem renderer (host/stem.c: sim.c with APP_STEM, for offline soundtrack tools), from the same units
$CC -O2 -std=gnu99 -ffp-contract=off -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Werror \
    -I"$HERE" -I"$OUT/gen" -I"$ROOT/app" -I"$ROOT/app/dsp" \
    -o "$OUT/stem" "$HERE/stem.c" "$ROOT/app/dsp/fractal.c" "$ROOT/app/dsp/music.c" "$ROOT/app/dsp/synth.c" -lm
status=0
for t in "$HERE"/tests/*.txt; do
    name="$(basename "$t" .txt)"
    mkdir -p "$OUT/$name"
    echo "== $name"
    "$OUT/sim" "$t" "$OUT/$name" || status=1
    for p in "$OUT/$name"/*.ppm; do
        [ -f "$p" ] || continue
        python3 -c "import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])" "$p" "${p%.ppm}.png"
        rm "$p"
    done
done
# the pitch and aliasing checks on 4_audio's recordings, the effects', the matrix's, STRING's, CHAOS's and DRUMS', and
# the four engines' levels, Appendix H's effects, speaker and tail, Appendix M.5's reverb (needs numpy)
if python3 -c 'import numpy' 2>/dev/null; then
    echo "== audio_check"
    python3 "$HERE/audio_check.py" "$OUT/4_audio" || status=1
    echo "== fx_check"
    python3 "$HERE/fx_check.py" "$OUT/9_fx" "$OUT/10_matrix" || status=1
    echo "== string_check"
    python3 "$HERE/string_check.py" "$OUT/16_string" || status=1
    echo "== chaos_check"
    python3 "$HERE/chaos_check.py" "$OUT/17_chaos" || status=1
    echo "== drum_check"
    python3 "$HERE/drum_check.py" "$OUT/18_drums" || status=1
    echo "== level_check"
    python3 "$HERE/level_check.py" "$OUT/19_together" || status=1
    echo "== extras_check"
    python3 "$HERE/extras_check.py" "$OUT/21_extras" || status=1
    echo "== reverb_check"
    python3 "$HERE/reverb_check.py" "$OUT/28_reverb" || status=1
fi
# (Appendix P) the web editor's tables, made again from the firmware's: web/editor/fractal_data.js must be the same;
# and the editor's SysEx codec against the firmware's own dumps (34_sysex; needs node)
echo "== web_data"
mkdir -p "$OUT/web_data"
if ! "$OUT/sim" "$HERE/web_data.txt" "$OUT/web_data" >/dev/null ||
   ! cmp -s "$OUT/web_data/fractal_data.js" "$ROOT/web/editor/fractal_data.js"; then
    echo "FAIL web/editor/fractal_data.js is out of date: build/host/sim host/web_data.txt web/editor"
    status=1
fi
# the stem renderer: host/stem_test.txt's frames exactly, not silent, the same bytes twice
echo "== stem"
mkdir -p "$OUT/stem_test"
if ! "$OUT/stem" "$OUT/stem_test/a.f32" "$HERE/stem_test.txt" || ! "$OUT/stem" "$OUT/stem_test/b.f32" "$HERE/stem_test.txt" ||
   ! cmp -s "$OUT/stem_test/a.f32" "$OUT/stem_test/b.f32" ||
   ! python3 -c 'import sys, struct
b = open(sys.argv[1], "rb").read()
n = len(b) // 8
v = struct.unpack("<%df" % (2 * n), b)
peak = max(abs(x) for x in v)
print("  stem: %d frames, peak %.3f" % (n, peak))
sys.exit(0 if n == 88200 and 0.01 < peak < 4.0 else 1)' "$OUT/stem_test/a.f32"; then
    echo "FAIL the stem renderer (host/stem.c, host/stem_test.txt)"
    status=1
fi
# in_tune: a pitch-modulated sound held at 440 Hz (cents spread of 8 windows < 5, centre within 6 cents); without
# it the same sound drifts (spread > 30), so the check sees the difference
grep -v '^in_tune' "$HERE/stem_tune_test.txt" > "$OUT/stem_test/drift.txt"
if ! "$OUT/stem" "$OUT/stem_test/tune.f32" "$HERE/stem_tune_test.txt" ||
   ! "$OUT/stem" "$OUT/stem_test/drift.f32" "$OUT/stem_test/drift.txt" ||
   ! python3 -c 'import sys, struct, math
def cents(path):
    b = open(path, "rb").read()
    v = struct.unpack("<%df" % (len(b) // 4), b)
    x = [v[2 * i] + v[2 * i + 1] for i in range(len(v) // 2)]
    out = []
    for w in range(8):                            # 8 windows of 2048 frames from 0.2 s on, every 0.2 s
        s = x[8820 + w * 8820: 8820 + w * 8820 + 2048]
        best, lag = -1e30, 0
        for k in range(80, 121):                  # 367 .. 551 Hz
            c = sum(s[i] * s[i + k] for i in range(2048 - k)) / (2048 - k)
            if c > best:
                best, lag = c, k
        a, b0, c = [sum(s[i] * s[i + k] for i in range(2048 - k)) / (2048 - k) for k in (lag - 1, lag, lag + 1)]
        lag += 0.5 * (a - c) / (a - 2 * b0 + c)
        out.append(1200 * math.log2(44100 / lag / 440))
    return out
t, d = cents(sys.argv[1]), cents(sys.argv[2])
st, sd = max(t) - min(t), max(d) - min(d)
mid = sorted(t)[4]
print("  stem in_tune: spread %.1f cents, centre %+.1f; without: spread %.1f" % (st, mid, sd))
sys.exit(0 if st < 5 and abs(mid) < 6 and sd > 30 else 1)' "$OUT/stem_test/tune.f32" "$OUT/stem_test/drift.f32"; then
    echo "FAIL the stem renderer's in_tune (host/stem.c, host/stem_tune_test.txt)"
    status=1
fi
# the one-page editor (web/fractalscope-editor.html) must be web/editor/ as it is now
echo "== editor_bundle"
if ! python3 "$HERE/bundle_editor.py" "$OUT/web_data/fractalscope-editor.html" ||
   ! cmp -s "$OUT/web_data/fractalscope-editor.html" "$ROOT/web/fractalscope-editor.html"; then
    echo "FAIL web/fractalscope-editor.html is out of date: python3 host/bundle_editor.py"
    status=1
fi
if command -v node >/dev/null 2>&1; then
    echo "== sysex_check"
    node "$HERE/sysex_check.js" "$OUT/34_sysex" || status=1
fi
exit $status
