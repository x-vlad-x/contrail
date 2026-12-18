#!/usr/bin/env bash
# Checks out Telegram Desktop at the release tag pinned in build-env/build-inputs.lock.json into tdesktop/,
# with the tgcalls submodule, and verifies its commits, call tones, and language file against the lock file.
#
#   tools/fetch-tdesktop.sh
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
URL=$(python3 tools/build_inputs_lock.py get tdesktop.url)
TAG=$(python3 tools/build_inputs_lock.py get tdesktop.tag)
COMMIT=$(python3 tools/build_inputs_lock.py get tdesktop.commit)
TGCALLS=$(python3 tools/build_inputs_lock.py get tdesktop.tgcalls.path)
die() { echo "tdesktop/: $*" >&2; exit 1; }

at_tag() {
  local head
  head=$(git -C tdesktop rev-parse HEAD)
  [[ $head == "$COMMIT" ]] || die "at $head, not $TAG ($COMMIT)"
}
if [[ ! -e tdesktop/.git ]]; then
  git -c advice.detachedHead=false clone -q --depth 1 --branch "$TAG" "$URL" tdesktop
  at_tag  # before its .gitmodules is trusted
  git -C tdesktop submodule update -q --init --depth 1 "$TGCALLS"
fi
python3 tools/build_inputs_lock.py verify-tdesktop tdesktop
echo "Telegram Desktop $TAG, tgcalls $(git -C "tdesktop/$TGCALLS" rev-parse HEAD)"
