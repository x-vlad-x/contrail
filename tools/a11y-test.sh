#!/usr/bin/env bash
# What a screen reader gets, without a device: the scenario under Xvfb with an AT-SPI bus of its own. Every
# interactive node of the chat list, a chat and a chat with media has a name (TM-100), and message rows can take the
# keyboard focus (TM-102). The keyboard itself is checked in tools/td-ui-test.sh (section 20).
#   tools/a11y-test.sh [binary]        default build-td/agent-chat/contrail
set -euo pipefail
BIN=$(realpath "${1:-build-td/agent-chat/contrail}")
HERE=$(cd "$(dirname "$0")" && pwd)
find_tool() {
  local name
  for name in "/usr/lib/$1" "/usr/libexec/$1" "/usr/lib/at-spi2-core/$1"; do
    [[ -x $name ]] && { echo "$name"; return; }
  done
  echo "no $1 (at-spi2-core)" >&2
  exit 2
}
LAUNCHER=$(find_tool at-spi-bus-launcher)
REGISTRY=$(find_tool at-spi2-registryd)
python3 -c "import gi; gi.require_version('Atspi', '2.0')" 2> /dev/null || { echo "needs gi with Atspi 2.0" >&2; exit 2; }
# Built in the Debian container: the libraries tools/td-ui-test.sh copied from it.
[[ -d ~/.cache/contrail-scenario/libs ]] && export LD_LIBRARY_PATH=~/.cache/contrail-scenario/libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
if [[ -z ${CONTRAIL_A11Y_INNER:-} ]]; then
  work=$(mktemp -d)
  mkdir -m 700 "$work/runtime"
  exec env CONTRAIL_A11Y_INNER=1 CONTRAIL_A11Y_WORK="$work" XDG_RUNTIME_DIR="$work/runtime" XDG_CACHE_HOME="$work/cache" \
    XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data" XDG_STATE_HOME="$work/state" \
    dbus-run-session -- xvfb-run -a -s '-screen 0 420x900x24' "$0" "$BIN"
fi
WORK=$CONTRAIL_A11Y_WORK
P= AT= REG=
# Under set -e a failing command in the trap would turn a pass into exit 1: processes already gone, mounts still busy.
trap 'kill $P $AT $REG 2> /dev/null || true; rm -rf "$WORK" 2> /dev/null || true' EXIT
# The bus is started here: activated, its registry would be a systemd unit, which this session doesn't have.
"$LAUNCHER" --launch-immediately & AT=$!
sleep 1
"$REGISTRY" & REG=$!
sleep 0.5

mkdir -p "$WORK/data" "$WORK/config"
CONTRAIL_SCENARIO=120 CONTRAIL_SCENARIO_PHOTOS=1 CONTRAIL_DEBUG=1 GSETTINGS_BACKEND=memory LANG=C.UTF-8 \
  ADW_DISABLE_PORTAL=1 GDK_BACKEND=x11 "$BIN" > "$WORK/log.txt" 2>&1 &
P=$!
for _ in $(seq 100); do
  gdbus introspect --session --dest io.github.x_vlad_x.Contrail.Devel --object-path /io/github/x_vlad_x/Contrail/Devel \
    > /dev/null 2>&1 && break
  kill -0 "$P" 2> /dev/null || { echo "FAIL: it exited: $(tail -3 "$WORK/log.txt")"; exit 1; }
  sleep 0.2
done
sleep 2
c() {
  gdbus call --session --dest io.github.x_vlad_x.Contrail.Devel --object-path /io/github/x_vlad_x/Contrail/Devel \
    --method org.gtk.Actions.Activate debug "[<'$1'>]" '{}' > /dev/null
  sleep "${2:-0.3}"
}
failed=0
check() {
  local line
  line=$(python3 "$HERE/atspi-check.py" "$1") || failed=1
  echo "$line"
  [[ $1 != chat* || ($line == *' focusable_list_items='* && $line != *' focusable_list_items=0 '*) ]] \
    || { echo "FAIL: $1: message rows can't take the focus"; failed=1; }
}
check list
c 'chat 0' 3
check chat
c 'chat 42' 3
check chat-media
if grep -E 'CRITICAL' "$WORK/log.txt" | head -3 | grep .; then failed=1; fi
(( failed )) && { echo "FAIL"; exit 1; }
echo "PASS"
