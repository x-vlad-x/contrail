#!/usr/bin/env bash
# Runs on this machine, in podman, what GitHub Actions runs for a pull request (.github/workflows/ci.yml), to see
# it pass before a push: the workflow's Debian image and packages (read from it), a clean copy of the committed
# HEAD (no uncommitted files, no deps-tgcalls/ or deps-x86_64/, so calls are built without sound and video, as there)
# and TDLib in deps-td (built at the pinned commit if it isn't there yet).
#   tools/ci-local.sh [asan|ui]    both by default; ui, with the UI suite, takes about 20 minutes
# A failure keeps that copy, its builds and the UI suite's log and screenshots in build-td/ci-local.*.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
ROOT=$PWD
WORKFLOW=.github/workflows/ci.yml

case ${1:-all} in
  asan) LEGS=(ON) ;;
  ui) LEGS=(OFF) ;;
  all) LEGS=(ON OFF) ;;
  *) echo "usage: $0 [asan|ui]" >&2; exit 2 ;;
esac

image=$(sed -n 's/^ *container: *//p' "$WORKFLOW" | sort -u)
[[ -n $image && $image != *$'\n'* ]] || { echo "$WORKFLOW: one container image expected" >&2; exit 1; }
# Every package its jobs install: the words after --no-install-recommends, over the lines a backslash continues.
packages=$(awk '/apt-get install/ { on = 1; sub(/.*--no-install-recommends/, "") }
  on { more = /\\$/; sub(/\\$/, ""); print; if (!more) on = 0 }' "$WORKFLOW" | tr -s ' ' '\n' | grep . | sort -u | xargs)
printf 'FROM %s\nRUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends %s\n' \
  "$image" "$packages" | podman build -q -t localhost/contrail-ci -f - build-env >/dev/null

sha=$(git rev-parse HEAD)
[[ -z $(git status --porcelain) ]] || echo "Uncommitted changes are not tested, only $sha." >&2
mkdir -p build-td deps-td
work=$(mktemp -d "$ROOT/build-td/ci-local.XXXXXX")
trap 'status=$?; if ((status)); then echo "FAILED, kept: $work" >&2; else rm -rf "$work"; fi' EXIT
git clone -q --no-checkout "$ROOT" "$work/src"
git -C "$work/src" checkout -q --detach "$sha"
# The scenario transport never reaches Telegram: placeholders do for the API credentials.
printf 'TELEGRAM_API_ID=1\nTELEGRAM_API_HASH=placeholder\n' > "$work/src/api-credentials.env"

# --init: xvfb-run waits for a signal from Xvfb that never reaches the container's first process. An hour for
# a step, so that a hang fails.
run() {
  echo "== $*"
  podman run --rm --init --timeout 3600 --userns=keep-id -v "$work/src":/src:z -v "$ROOT/deps-td":/src/deps-td:z -w /src \
    -e BUILD_DIR -e CONTRAIL_SANITIZE localhost/contrail-ci "$@"
}

run build-env/build-tdlib.sh x86_64
for sanitize in "${LEGS[@]}"; do
  export BUILD_DIR=build-td/ci-$sanitize CONTRAIL_SANITIZE=$sanitize
  run build-env/build-td.sh x86_64 test
  run xvfb-run -a ctest --test-dir "$BUILD_DIR" --output-on-failure --no-tests=error
  if [[ $sanitize == ON ]]; then
    run env GTK_A11Y=none dbus-run-session -- xvfb-run -a tools/test-gtk.sh
  else
    run python3 -m unittest discover tests
    mkdir -p "$work/src/ui-work"
    run env TMPDIR=/src/ui-work tools/td-ui-test.sh "$BUILD_DIR/contrail"
  fi
done
echo "PASS: $sha"
