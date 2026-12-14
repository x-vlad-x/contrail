#!/bin/sh
# Runs inside a disposable test container (see tools/smoke-test.sh): starts an installed Contrail on a virtual
# X display without network, on the scripted transport (CONTRAIL_SCENARIO, gtk-ui/td/scenario.cpp: a made-up
# account, nothing reaches Telegram's servers) with a temporary data directory, goes through the chats and the
# settings, and saves what is on the screen.
#   run-demo.sh OUTPUT_DIR APP_ID COMMAND...      e.g. run-demo.sh /out io.github.x_vlad_x.Contrail.Devel contrail-td
# SMOKE_HOOKS=absent is for the release, built without the debug actions and the scripted transport: started with
# the variables that would switch them on, it must show no debug action, come up on TDLib (its database made; the
# script runs off the network, tools/smoke-test.sh), and quit cleanly.
set -eu
# A session bus of its own (the program registers its application ID and debug actions on it).
HOOKS=${SMOKE_HOOKS:-present}
if [ -z "${SMOKE_IN_SESSION:-}" ]; then
  SMOKE_IN_SESSION=1 exec dbus-run-session -- "$0" "$@"
fi
OUT=$1 APP_ID=$2; shift 2
OBJECT=/$(echo "$APP_ID" | tr . /)
mkdir -p "$OUT"
export HOME="$(mktemp -d)" LANG=C.UTF-8 LC_ALL=C.UTF-8 LANGUAGE=en GTK_A11Y=none NO_AT_BRIDGE=1
export XDG_RUNTIME_DIR="$HOME/runtime"
[ -z "${SMOKE_DARK:-}" ] || export ADW_DEBUG_COLOR_SCHEME=prefer-dark
mkdir -m 700 "$XDG_RUNTIME_DIR"
# The release reaches for Telegram: no way out but the loopback's unreachable routes.
if [ "$HOOKS" = absent ] && { tail -n +2 /proc/net/route | grep -q . || awk '$10 != "lo"' /proc/net/ipv6_route | grep -q .; }; then
  echo "The network is reachable" >&2
  exit 1
fi

"$@" --version | tee "$OUT/version.txt"
[ -s "$OUT/version.txt" ]

# A free display, told once the server takes connections: on the phone it starts in a few seconds.
SIZE=1280x800
Xvfb -displayfd 3 -screen 0 ${SIZE}x24 -nolisten tcp 3> "$HOME/display" >/dev/null 2>&1 &
XVFB=$!
i=0
until [ -s "$HOME/display" ]; do
  i=$((i + 1))
  if [ $i -gt 300 ] || ! kill -0 $XVFB 2>/dev/null; then echo "Xvfb did not start" >&2; exit 1; fi
  sleep 0.1
done
export DISPLAY=:$(cat "$HOME/display") GDK_BACKEND=x11
trap 'kill $XVFB 2>/dev/null || true' EXIT

# The X server's view of the screen, when ffmpeg is available (it is on FuriOS).
shot() {
  if command -v ffmpeg >/dev/null; then
    ffmpeg -loglevel error -f x11grab -video_size $SIZE -i "$DISPLAY" -frames:v 1 -y "$OUT/$1.png" < /dev/null || true
  fi
}

cmd() {
  gdbus call --session --timeout "${SMOKE_TIMEOUT:-120}" --dest "$APP_ID" --object-path "$OBJECT" \
    --method org.gtk.Actions.Activate debug "[<'$1'>]" '{}' >/dev/null
  sleep "${2:-2}"
}
# The newest "tree" the program logged has TEXT in it.
shown() {
  cmd tree 1
  sed -n '/tree$/,$p' "$OUT/contrail.log" | tail -n 400 | grep -q "$1" || {
    echo "Not on the screen: $1" >&2
    tail -n 60 "$OUT/contrail.log" >&2
    exit 1
  }
}

CONTRAIL_SCENARIO=1 CONTRAIL_DEBUG=1 "$@" > "$OUT/contrail.log" 2>&1 &
APP=$!
# The program is up once its debug actions answer (under emulation this can take minutes).
i=0
until gdbus introspect --session --dest "$APP_ID" --object-path "$OBJECT" 2>/dev/null | grep -q org.gtk.Actions; do
  i=$((i + 1))
  if [ $i -gt 600 ] || ! kill -0 $APP 2>/dev/null; then
    echo "Contrail did not start; log:" >&2
    tail -n 50 "$OUT/contrail.log" >&2
    exit 1
  fi
  sleep 1
done
sleep "${SMOKE_SETTLE:-5}"
if [ "$HOOKS" = absent ]; then
  gdbus call --session --dest "$APP_ID" --object-path "$OBJECT" --method org.gtk.Actions.List > "$OUT/actions.txt"
  cat "$OUT/actions.txt"
  if grep -q "'debug'" "$OUT/actions.txt"; then echo "The release has the debug action" >&2; exit 1; fi
  # TDLib's database, which the scripted transport never makes (on the phone TDLib can take a while to start).
  i=0
  until find "$HOME" -path '*contrail*' -name td.binlog > "$OUT/tdlib.txt" && [ -s "$OUT/tdlib.txt" ] || [ $i -gt 60 ]; do
    i=$((i + 1))
    sleep 1
  done
  if [ ! -s "$OUT/tdlib.txt" ]; then
    echo "Not on TDLib: the scripted transport? Its home:" >&2
    find "$HOME" -path "$XDG_RUNTIME_DIR" -prune -o -type f -print >&2
    exit 1
  fi
  echo "On TDLib after $i s"
  shot 1-start
  # To the program itself: Flatpak's bwrap runs it as a grandchild of COMMAND, which then quits as it did.
  pids=$APP program=
  while [ -n "$pids" ] && [ -z "$program" ]; do
    for pid in $pids; do [ "$(cat /proc/$pid/comm 2>/dev/null)" = contrail ] && program=$pid && break; done
    pids=$(for pid in $pids; do pgrep -P $pid || true; done)
  done
  if [ -z "$program" ]; then echo "No contrail process under $APP" >&2; exit 1; fi
  kill -TERM $program
  i=0
  while kill -0 $APP 2>/dev/null; do
    i=$((i + 1))
    if [ $i -gt 60 ]; then echo "Contrail did not quit" >&2; kill -KILL $APP; exit 1; fi
    sleep 1
  done
  status=0
  wait $APP || status=$?
  kill $XVFB 2>/dev/null || true
  if [ $status != 0 ]; then echo "Contrail quit with $status" >&2; exit 1; fi
  if grep -E "CRITICAL" "$OUT/contrail.log"; then exit 1; fi
  exit 0
fi
shown '"Friend 1"'
shot 1-chats
cmd "chat 0" 4
cmd state 1
grep -q "chat state:" "$OUT/contrail.log"
shot 2-chat
cmd back
cmd settings 2
shown "Notifications"
shot 3-settings
cmd back
cmd about 2
shot 4-about

kill -TERM $APP
wait $APP || true
kill $XVFB 2>/dev/null || true
# The program ran every command and quit cleanly.
grep -q "About: shown" "$OUT/contrail.log"
! grep -E "CRITICAL|Segmentation|Aborted" "$OUT/contrail.log"
