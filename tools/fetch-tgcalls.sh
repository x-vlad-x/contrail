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

[[ $URL =~ ^https://[^[:space:]]+$ ]] || die "unsafe tgcalls URL: $URL"
[[ $COMMIT =~ ^[0-9a-f]{40}$ ]] || die "invalid tgcalls commit: $COMMIT"

if [[ ! -e $DIR/.git ]]; then
  if [[ -e $DIR && -n $(ls -A -- "$DIR" 2>/dev/null || true) ]]; then
    die "$DIR exists and is not empty"
  fi
  mkdir -p -- "$DIR"
  git init -q -- "$DIR"
  git -C "$DIR" remote add origin -- "$URL"
  git -C "$DIR" fetch -q --depth=1 --no-recurse-submodules origin "$COMMIT"
  [[ $(git -C "$DIR" rev-parse FETCH_HEAD) == "$COMMIT" ]] || die "fetched unexpected commit"
  git -C "$DIR" -c advice.detachedHead=false checkout -q --detach --no-recurse-submodules FETCH_HEAD --
elif [[ $(git -C "$DIR" rev-parse --verify -q HEAD || true) != "$COMMIT" ]]; then
  [[ -z $(git -C "$DIR" status --porcelain) ]] || die "$DIR has local changes"
  if [[ $(git -C "$DIR" remote get-url origin 2>/dev/null || true) != "$URL" ]]; then
    git -C "$DIR" remote set-url origin -- "$URL"
  fi
  if ! git -C "$DIR" cat-file -e "$COMMIT^{commit}" 2>/dev/null; then
    git -C "$DIR" fetch -q --depth=1 --no-recurse-submodules origin "$COMMIT"
    [[ $(git -C "$DIR" rev-parse FETCH_HEAD) == "$COMMIT" ]] || die "fetched unexpected commit"
    git -C "$DIR" -c advice.detachedHead=false checkout -q --detach --no-recurse-submodules FETCH_HEAD --
  else
    git -C "$DIR" -c advice.detachedHead=false checkout -q --detach --no-recurse-submodules "$COMMIT" --
  fi
fi
python3 "$ROOT/tools/build_inputs_lock.py" verify-tgcalls "$DIR"
echo "tgcalls $(git -C "$DIR" rev-parse HEAD)"
