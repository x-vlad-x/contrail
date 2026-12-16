#!/usr/bin/env bash
# Checks the built packages on the phone Contrail supports, the FuriPhone FLX1s with FuriOS (PHONE, default
# "furios", reached over SSH), the way users install them. The program runs on the scripted transport (a made-up
# account, nothing reaches Telegram), on a virtual X display, with a session bus and a home of its own: the screen,
# the account and the data of the Contrail already on the phone stay as they are.
# CONTRAIL_FLAVOUR (devel by default, as in tools/build-packages.sh) picks the packages. The release
# (CONTRAIL_FLAVOUR=stable) has no debug actions and no scripted transport: it is started with the variables that
# would switch them on, without network, and must show no debug action and quit cleanly (SMOKE_HOOKS=absent in
# tests/smoke/run-demo.sh); the test version, the same program otherwise, goes through the screens.
#
#   tools/smoke-test.sh deb       installed with apt (sudo) with the dependencies it declares, checked, then removed
#                                 with what it brought in, unless it was installed before
#   tools/smoke-test.sh flatpak   the test version: installed into the system Flatpak installation (sudo), where the
#                                 phone keeps its apps, never the user's; removed afterwards, unless it was installed
#                                 there before. The release (CONTRAIL_FLAVOUR=stable): into an installation of its own,
#                                 removed afterwards, so the user's Contrail stays as it is. Started with the command
#                                 of its exported desktop entry
#   tools/smoke-test.sh all       both
#
# Needs passwordless sudo on the phone for apt and Flatpak (xvfb is installed with it when missing). Screenshots
# need ffmpeg. SMOKE_DARK=1 runs the program with the dark style. Logs and screenshots go to
# out/smoke/<format>-arm64-flx1s/.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
PHONE="${PHONE:-furios}"
FLAVOUR="${CONTRAIL_FLAVOUR:-devel}"
read -r APP_ID NAME < <(python3 -c "import sys; sys.path.insert(0, 'tools'); import package
package.configure(sys.argv[1]); print(package.APP_ID, package.NAME)" "$FLAVOUR")
file_of() {
  python3 -c "import sys; sys.path.insert(0, 'tools'); import package; package.configure(sys.argv[1])
print(package.package_file(sys.argv[2], 'aarch64', package.package_version(sys.argv[1])))" "$FLAVOUR" "$1"
}
rsh() { ssh -o BatchMode=yes -o ConnectTimeout=10 "$PHONE" "$@"; }
REMOTE=.cache/contrail-smoke
# The release runs on TDLib: the whole run goes into a network namespace of its own (the same user), off the network.
HOOKS=present OFFLINE=
if [[ $FLAVOUR == stable ]]; then HOOKS=absent OFFLINE="unshare --map-current-user --net"; fi
# What puts the phone back after an install (deb or Flatpak): run when it is done, or when the script stops before
# that. The install holds LOCK on the phone (kept out of out/, which each run clears): stopped here, it may go on
# there, so the undo waits for it to end first.
UNDO=
LOCK=$REMOTE/install.lock
# UNDO is cleared only once done or reported: a signal in between leaves it to the exit, which tries again.
undo() {
  [[ -n $UNDO ]] || return 0
  if rsh "flock -w 600 $LOCK true && $UNDO"; then UNDO=; return 0; fi
  echo "warning: the phone was not put back, run there: $UNDO" >&2
  UNDO=
  return 1
}
trap undo EXIT
trap 'exit 129' HUP
trap 'exit 143' TERM
# installed user|system: whether the app is in that Flatpak installation on the phone: yes (0), no (1), can't tell (2).
installed() {
  local apps
  apps=$(rsh "flatpak list --$1 --app --columns=application") \
    || { echo "Can't tell whether $APP_ID is in the $1 Flatpak installation on $PHONE" >&2; return 2; }
  grep -qFx "$APP_ID" <<< "$apps" || return 1
}

prepare() {
  rsh "mkdir -p $REMOTE && rm -rf $REMOTE/out && mkdir -p $REMOTE/out"
  scp -q tests/smoke/run-demo.sh "$PHONE:$REMOTE/"
  rsh "chmod +x $REMOTE/run-demo.sh"
  rsh 'command -v Xvfb >/dev/null || sudo -n DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends xvfb'
}
# demo NAME COMMAND...: the scripted run (tests/smoke/run-demo.sh) on the phone, its results copied back.
demo() {
  local out=$1; shift
  local status=0
  rsh "SMOKE_HOOKS=$HOOKS SMOKE_DARK='${SMOKE_DARK:-}' SMOKE_SETTLE='${SMOKE_SETTLE:-8}' \
    $OFFLINE sh $REMOTE/run-demo.sh $REMOTE/out/$out $APP_ID $*" \
    < /dev/null || status=$?
  if ! { rm -rf "out/smoke/$out" && mkdir -p out/smoke; }; then
    echo "Can't clear out/smoke/$out for the logs and screenshots of this run" >&2
    [[ $status != 0 ]] || status=1
  elif ! scp -q -r "$PHONE:$REMOTE/out/$out" out/smoke/; then
    echo "The logs and screenshots of $out were not copied from $PHONE:$REMOTE/out/$out" >&2
    [[ $status != 0 ]] || status=1
  fi
  return $status
}

smoke_deb() {
  local file out=deb-arm64-flx1s
  file=$(file_of deb)
  [[ -f out/packages/$file ]] || { echo "No out/packages/$file: run tools/build-packages.sh" >&2; return 1; }
  echo "==> $file on $PHONE"
  scp -q "out/packages/$file" "$PHONE:$REMOTE/"
  # Whether it is installed already, and what apt would add: only what this run brings in goes again afterwards.
  # Both are asked in full, so that a query that fails stops the check instead of passing for "not installed" or
  # "nothing to add": the whole list of packages (one dpkg has never seen is simply not in it) and the whole plan.
  # The install is a reinstall that keeps changed config files, so the version checked is this file's (and is
  # compared with it), and it never removes a package: a plan that would is refused before anything changes.
  local query="dpkg-query -W -f='\${db:Status-Status} \${Package} \${binary:Package}\\n'"
  # It waits up to five minutes for the phone's own package lock (an update running there).
  local how="install --reinstall --no-remove --no-install-recommends -o Dpkg::Options::=--force-confold"
  how+=" -o DPkg::Lock::Timeout=300"
  how+=" ./$REMOTE/$file"
  local debs plan before lists added kept
  debs=$(rsh "$query") || { echo "Can't tell whether $NAME is installed on $PHONE" >&2; return 1; }
  before=$(awk -v p="$NAME" '$2 == p {print $1; exit}' <<< "$debs")
  case ${before:-not-installed} in
    installed|not-installed|config-files) ;;
    *) echo "$NAME is $before on $PHONE: put it right there first" >&2; return 1 ;;
  esac
  plan=$(rsh "apt-get -s $how" 2> /tmp/smoke-apt.log) \
    || { cat /tmp/smoke-apt.log >&2; echo "apt can't install $file on $PHONE" >&2; return 1; }
  # What the plan installs that is not on the phone ("Inst name (new ...", no old version in brackets): new to it
  # (dpkg knows it as not-installed, or not at all), or removed earlier with its config files kept. An upgrade
  # ("Inst name [old] (new ...") was there before and stays, at the new version: said so, as nothing takes it back.
  local upgraded
  lists=$(awk -v p="$NAME" 'NR == FNR {st[$3] = $1; if (!($2 in st) || st[$2] == "not-installed") st[$2] = $1; next}
    $1 == "Inst" && $3 ~ /^\(/ {s = ($2 in st) ? st[$2] : "not-installed"
      if (s == "not-installed") a = a $2 " "; else if (s == "config-files") k = k $2 " "}
    $1 == "Inst" && $3 ~ /^\[/ && $2 != p {u = u $2 " "}
    END {print a "|" k "|" u}' <(printf '%s\n' "$debs") <(printf '%s\n' "$plan"))
  IFS='|' read -r added kept upgraded <<< "$lists"
  [[ -z $upgraded ]] || echo "warning: apt upgrades ${upgraded% } on $PHONE, and they stay upgraded" >&2
  # Not installed before: afterwards the new packages are purged and the others go back to their config files (the
  # test version's), in whatever state dpkg has them then, so an install that failed half-way is undone too, and one
  # that left nothing behind needs nothing. dpkg, not apt: it refuses to take a package that was there before with
  # them. All are removed in one call, as dpkg takes a package only together with what depends on it, then the new
  # ones purged. Anything not put back when it is done fails the undo. Installed before: it stays, now the version
  # checked, and so does what this version needs in addition, said so.
  if [[ $before == installed ]]; then
    added+=$kept
    [[ -z $added ]] || echo "warning: $NAME stays on $PHONE, and with it what it brings in: ${added% }" >&2
  else
    local gone back
    printf -v gone "awk '\$1 != \"not-installed\" && (index(\" %s\", \" \" \$2 \" \") || index(\" %s\", \" \" \$3 \" \")) \
{print \$3}'" "$added" "$added"
    printf -v back "awk '\$1 != \"not-installed\" && \$1 != \"config-files\" \
&& (index(\" %s\", \" \" \$2 \" \") || index(\" %s\", \" \" \$3 \" \")) {print \$3}'" "$kept" "$kept"
    UNDO="debs=\$($query) && pkgs=\$(printf '%s\\n' \"\$debs\" | $gone) && conf=\$(printf '%s\\n' \"\$debs\" | $back) \
      && { [ -z \"\$pkgs\$conf\" ] || sudo -n dpkg --remove \$pkgs \$conf > /dev/null; } \
      && { [ -z \"\$pkgs\" ] || sudo -n dpkg --purge \$pkgs > /dev/null; } \
      && debs=\$($query) && [ -z \"\$(printf '%s\\n' \"\$debs\" | $gone; printf '%s\\n' \"\$debs\" | $back)\" ]"
  fi
  local status=0
  if ! rsh "flock $LOCK sudo -n DEBIAN_FRONTEND=noninteractive apt-get -y -qq $how" > /tmp/smoke-apt.log 2>&1; then
    tail -n 30 /tmp/smoke-apt.log >&2
    echo "$file did not install on the phone" >&2
    status=1
  fi
  [[ $status != 0 ]] || rsh "want=\$(dpkg-deb -f ./$REMOTE/$file Version) && info=\$(dpkg -s $NAME) \
    && printf '%s\\n' \"\$info\" | sed -n '/^Version/p;/^Depends/p' \
    && { printf '%s\\n' \"\$info\" | grep -qxF \"Version: \$want\" || { echo \"$NAME \$want is not what is installed\" >&2; false; }; } \
    && $NAME --check-libs" || status=$?
  [[ $status != 0 ]] || demo "$out" "$NAME" || status=$?
  undo || status=1
  return $status
}

smoke_flatpak() {
  local file out=flatpak-arm64-flx1s
  file=$(file_of flatpak)
  [[ -f out/packages/$file ]] || { echo "No out/packages/$file: run tools/build-packages.sh" >&2; return 1; }
  echo "==> $file on $PHONE"
  scp -q "out/packages/$file" "$PHONE:$REMOTE/"
  # The phone keeps its apps in the system installation. Flatpak looks into the user's installation first, so
  # nothing goes there: an app in it would sit on top of the system's. The test version (its own app ID) goes into
  # the system installation with sudo and is removed afterwards, unless it was there before: then it stays, now
  # the version checked, as the deb does. The release has the app ID of the user's own Contrail, which a system
  # install would replace (and its account would need a new sign-in): it goes into an installation of its own,
  # which takes the runtime from the system's, and is removed afterwards.
  local fp admin scope
  if [[ $FLAVOUR == stable ]]; then
    fp="env FLATPAK_USER_DIR=\$HOME/$REMOTE/flatpak-user flatpak" admin=$fp scope=--user
    UNDO="rm -rf $REMOTE/flatpak-user"
    rsh "rm -rf $REMOTE/flatpak-user && mkdir -p $REMOTE/flatpak-user"
  else
    fp=flatpak admin="sudo -n flatpak" scope=--system
    local in_user=0 in_system=0
    installed user || in_user=$?
    installed system || in_system=$?
    ((in_user != 2 && in_system != 2)) || return 1
    ((in_user != 0)) || echo "warning: $APP_ID is also in the user's Flatpak installation on the phone, left there" >&2
    # Gone already (the install failed) is put back too; a list that fails is not.
    ((in_system != 1)) || UNDO="apps=\$(flatpak list --system --app --columns=application) && { \
      ! printf '%s\\n' \"\$apps\" | grep -qFx $APP_ID \
      || sudo -n flatpak uninstall --system -y --noninteractive $APP_ID > /dev/null; }"
  fi
  local status=0
  rsh "set -e; export LC_ALL=C; flock $LOCK $admin install $scope -y --noninteractive --reinstall --no-deps --no-related \
      --bundle $REMOTE/$file > /dev/null
    info=\$($fp info $scope $APP_ID)
    printf '%s\\n' \"\$info\" | sed -n '/Version\\|Runtime\\|Arch\\|Commit\\|Installation/p'" || status=$?
  # As the menu starts it, but on the virtual display: Flatpak drops the caller's GDK_BACKEND, and FuriOS's flatpak
  # wrapper gives every app the phone's Wayland socket, so without --env the program would draw on the phone's screen.
  local launcher=
  [[ $status != 0 ]] || launcher=$(rsh "sed -n 's/^Exec=.* --command=\\([^ ]*\\) .*/\\1/p' \
    \$($fp info $scope --show-location $APP_ID)/export/share/applications/$APP_ID.desktop") || status=$?
  if [[ $status != 0 ]]; then
    echo "$file did not install on the phone" >&2
  elif [[ -z $launcher ]]; then
    echo "No launcher in the exported desktop entry" >&2
    status=1
  else
    # The release is given the variables as the test version is, in so many words.
    demo "$out" "$fp run $scope --socket=x11 --nosocket=wayland --env=GDK_BACKEND=x11 \
      ${OFFLINE:+--env=CONTRAIL_DEBUG=1 --env=CONTRAIL_SCENARIO=1} --command=$launcher $APP_ID" || status=$?
  fi
  undo || status=1
  return $status
}

[[ $# -gt 0 ]] || { sed -n '2,22p' "$0"; exit 2; }
prepare
for target in "$@"; do
  case $target in
    all) smoke_deb; smoke_flatpak ;;
    deb) smoke_deb ;;
    flatpak) smoke_flatpak ;;
    *) sed -n '2,22p' "$0"; exit 2 ;;
  esac
done
echo "Logs and screenshots: out/smoke/"
