#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Build FractalScope with fm1-base (in base/, or FM1_BASE).
#   ./build.sh                  app/build/fractalscope.fwsc (needs JieLi's toolchain and the AC79 SDK's files)
#   ./build.sh --host           fm1-base's own host simulator of the app
#   ./build.sh --web            fm1-base's browser emulator of the app
#   ./build.sh --rfm1           the app as an .rfm1 (app/build/rfm1/): the FM-1 Browser Simulator, RemoteFM1, FM1VST;
#                               needs Emscripten's emcc on the PATH (source ~/emsdk/emsdk_env.sh)
#   ./build.sh --release X.Y    a release package
#   JIELI_TOOLCHAIN  JieLi Linux toolchain (default: fm1-base's .toolchain/ from its tools/setup_toolchain.sh, else
#                    ~/.jieli/toolchain from its tools/get_toolchain.sh)
#   AC79_SDK         JieLi AC79 SDK checkout (default: fm1-base's .toolchain/ac79-sdk, else ~/fw-AC79_AIoT_SDK)
# On macOS (Apple silicon) fm1-base runs JieLi's Linux tools in a linux/amd64 container: Docker or podman must be running.
#   FM1_BASE         an fm1-base checkout (default: base/ - git clone --recursive https://github.com/charlesvestal/fm1-base base)
set -e
cd "$(dirname "$0")"
BASE="${FM1_BASE:-base}"
[ -f "$BASE/tools/build.py" ] || {
    echo "build.sh: no fm1-base in $BASE/ (git clone --recursive https://github.com/charlesvestal/fm1-base $BASE)" >&2
    exit 1
}
# fm1-base's own Python (base/.venv, made by its tools/setup_toolchain.sh) has Pillow for the fonts; PYTHON overrides it
if [ -z "${PYTHON:-}" ]; then
    if [ -x "$BASE/.venv/bin/python" ]; then PYTHON="$BASE/.venv/bin/python"; else PYTHON=python3; fi
fi
"$PYTHON" -c 'import PIL' 2>/dev/null || {
    echo "build.sh: $PYTHON has no Pillow (run $BASE/tools/setup_toolchain.sh, or pip3 install pillow)" >&2
    exit 1
}
exec "$PYTHON" "$BASE/tools/build.py" app "$@"
