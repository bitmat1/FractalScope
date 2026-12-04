#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Build FRACTAL with fm1-base (in base/, or FM1_BASE).
#   ./build.sh                  app/build/fractal.fwsc (needs JieLi's toolchain and the AC79 SDK's files)
#   ./build.sh --host           fm1-base's own host simulator of the app
#   ./build.sh --web            fm1-base's browser emulator of the app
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
exec "${PYTHON:-python3}" "$BASE/tools/build.py" app "$@"
