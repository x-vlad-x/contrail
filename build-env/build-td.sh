#!/usr/bin/env bash
# Builds Contrail on TDLib. Needs build-env/build-tdlib.sh first and api-credentials.env.
#   build-env/run.sh build-env/build-td.sh aarch64             for the phone (cross container)
#   podman run --rm --userns=keep-id -v "$PWD":/src:z -w /src localhost/contrail-desktop \
#     build-env/build-td.sh x86_64 [test]                      here, with the tests when "test" is given
set -euo pipefail
cd /src
ARCH=${1:?usage: $0 aarch64|x86_64 [test]}
# shellcheck disable=SC1091
source api-credentials.env
BUILD=${BUILD_DIR:-build-td/$ARCH}  # Another directory lets two builds run side by side.
ARGS=()
# Section calls: media remains optional when the WebRTC prefix is not mounted.
# Without CONTRAIL_CALLS the build has them when WebRTC is there (gtk-ui/CMakeLists.txt), whatever was cached.
if [[ -n ${CONTRAIL_CALLS:-} ]]; then
  ARGS+=(-DCONTRAIL_CALLS="$CONTRAIL_CALLS")
else
  ARGS+=(-UCONTRAIL_CALLS)
fi
if [[ $ARCH == aarch64 ]]; then
  ARGS+=(-DCMAKE_TOOLCHAIN_FILE=/src/build-env/aarch64-toolchain.cmake)
fi
if [[ ${2:-} == test ]]; then
  ARGS+=(-DCONTRAIL_TESTS=ON)
fi
# CONTRAIL_SANITIZE=ON: built with ASan and UBSan, to run the tests under them.
ARGS+=(-DCONTRAIL_SANITIZE="${CONTRAIL_SANITIZE:-OFF}")
# The debug actions and the scripted transport: what the tests and tools/phone.sh drive it with.
ARGS+=(-DCONTRAIL_TEST_HOOKS=ON)
cmake -S gtk-ui -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCONTRAIL_TD_DIR=/src/deps-td \
  -DTELEGRAM_API_ID="$TELEGRAM_API_ID" -DTELEGRAM_API_HASH="$TELEGRAM_API_HASH" "${ARGS[@]}" >/dev/null
ninja -C "$BUILD"
# What tools/phone.sh td-install puts on the phone.
if [[ $ARCH == aarch64 ]]; then
  aarch64-linux-gnu-strip -o "$BUILD/contrail.stripped" "$BUILD/contrail"
fi
