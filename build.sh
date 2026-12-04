#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Build FRACTAL with fm1-base (in base/, or FM1_BASE).
#   ./build.sh                  app/build/fractal.fwsc (needs JieLi's toolchain and the AC79 SDK's files)
#   ./build.sh --host           fm1-base's own host simulator of the app
#   ./build.sh --web            fm1-base's browser emulator of the app
#   ./build.sh --release X.Y    a release package
#   JIELI_TOOLCHAIN  JieLi Linux toolchain (default: ~/.jieli/toolchain; fm1-base tools/get_toolchain.sh)
#   AC79_SDK         JieLi AC79 SDK checkout (default: ~/fw-AC79_AIoT_SDK)
#   FM1_BASE         an fm1-base checkout (default: base/ - git clone --recursive https://github.com/charlesvestal/fm1-base base)
set -e
cd "$(dirname "$0")"
export JIELI_TOOLCHAIN="${JIELI_TOOLCHAIN:-$HOME/.jieli/toolchain}"
export AC79_SDK="${AC79_SDK:-$HOME/fw-AC79_AIoT_SDK}"
BASE="${FM1_BASE:-base}"
[ -f "$BASE/tools/build.py" ] || {
    echo "build.sh: no fm1-base in $BASE/ (git clone --recursive https://github.com/charlesvestal/fm1-base $BASE)" >&2
    exit 1
}
exec "${PYTHON:-python3}" "$BASE/tools/build.py" app "$@"
