#!/usr/bin/env bash
# Checks out Telegram Desktop at the release tag the packages are built from into tdesktop/, with the one submodule
# they use: tgcalls, compiled into calls. Its Dockerfile names the WebRTC the calls are built with
# (build-env/build-deps.sh). The release workflow (.github/workflows/release.yml) runs it; a tdesktop/ that is
# already there is only checked: at the tag, without changes, tgcalls at the commit the tag names.
#
#   tools/fetch-tdesktop.sh
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
TAG=v7.3.3  # Contrail 0.6.0 was built from it.
COMMIT=5c674f1f6a0f6ace55b67f8bc295138680fe588b
TGCALLS=Telegram/ThirdParty/tgcalls
die() { echo "tdesktop/: $*" >&2; exit 1; }

at_tag() {
  local head
  head=$(git -C tdesktop rev-parse HEAD)
  [[ $head == "$COMMIT" ]] || die "at $head, not $TAG ($COMMIT)"
}
if [[ ! -e tdesktop/.git ]]; then
  git -c advice.detachedHead=false clone -q --depth 1 --branch "$TAG" \
    https://github.com/telegramdesktop/tdesktop.git tdesktop
  at_tag  # before its .gitmodules is trusted
  git -C tdesktop submodule update -q --init --depth 1 "$TGCALLS"
fi
at_tag
# A leading space: checked out at the commit the tag records.
[[ $(git -C tdesktop submodule status -- "$TGCALLS") == " "* ]] || die "tgcalls is not at the commit $TAG names"
[[ -z $(git -C tdesktop status --porcelain -- . ":(exclude)Telegram/ThirdParty") &&
   -z $(git -C "tdesktop/$TGCALLS" status --porcelain) ]] || die "has local changes"
[[ -f tdesktop/$TGCALLS/tgcalls/Instance.cpp ]] || die "has no tgcalls"
echo "Telegram Desktop $TAG, tgcalls $(git -C "tdesktop/$TGCALLS" rev-parse HEAD)"
