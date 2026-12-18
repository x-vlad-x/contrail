#!/usr/bin/env bash
# Checks out tgcalls at the commit pinned in build-env/build-inputs.lock.json into deps-tgcalls/
# (or the given directory), and verifies it against the lock file.
#
#   tools/fetch-tgcalls.sh [dir]
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DIR="${1:-$ROOT/deps-tgcalls}"
URL=$(python3 "$ROOT/tools/build_inputs_lock.py" get tgcalls.url)
COMMIT=$(python3 "$ROOT/tools/build_inputs_lock.py" get tgcalls.commit)
die() { echo "tgcalls: $*" >&2; exit 1; }

if [[ ! -e $DIR/.git ]]; then
  if [[ -e $DIR && -n $(ls -A "$DIR" 2>/dev/null || true) ]]; then
    die "$DIR exists and is not empty"
  fi
  mkdir -p "$DIR"
  git init -q "$DIR"
  git -C "$DIR" remote add origin "$URL"
  git -C "$DIR" fetch -q --depth=1 origin "$COMMIT"
  git -C "$DIR" -c advice.detachedHead=false checkout -q --detach FETCH_HEAD
elif [[ $(git -C "$DIR" rev-parse HEAD) != "$COMMIT" ]]; then
  [[ -z $(git -C "$DIR" status --porcelain) ]] || die "$DIR has local changes"
  git -C "$DIR" cat-file -e "$COMMIT^{commit}" 2>/dev/null ||
    git -C "$DIR" fetch -q --depth=1 origin "$COMMIT"
  git -C "$DIR" -c advice.detachedHead=false checkout -q --detach "$COMMIT"
fi
python3 "$ROOT/tools/build_inputs_lock.py" verify-tgcalls "$DIR"
echo "tgcalls $(git -C "$DIR" rev-parse HEAD)"
