#!/usr/bin/env bash
# Checks whether a built Contrail program has what testing switches on (gtk-ui/test_hooks.hpp): the debug actions
# on the session bus (debug.cpp), the scripted transport (td/scenario.cpp) and its calls (call_media_scenario.cpp).
# The stable packages must not have them: without the names of the variables in it, nothing in the program can read
# CONTRAIL_DEBUG, CONTRAIL_SCENARIO or CONTRAIL_CALL_RELAY. Works on a stripped program of any architecture.
#   tools/check-test-hooks.sh PROGRAM absent|present
set -euo pipefail
usage="usage: $0 PROGRAM absent|present"
program=${1:?$usage}
expected=${2:?$usage}
[[ $expected == absent || $expected == present ]] || { echo "$usage" >&2; exit 2; }
[[ -f $program ]] || { echo "$program: no such file" >&2; exit 2; }
# The variables and what debug.cpp, background_debug.cpp and td/scenario.cpp log. Only strings the program keeps
# as they are: a short one compared or copied may become a number in the code.
markers=(CONTRAIL_DEBUG CONTRAIL_SCENARIO CONTRAIL_CALL_RELAY "debug: no window for" "settings: closed" "Scenario: phone number")
found=() missing=()
for marker in "${markers[@]}"; do
  if LC_ALL=C grep -aqF -- "$marker" "$program"; then found+=("$marker"); else missing+=("$marker"); fi
done
if [[ $expected == absent ]] && ((${#found[@]})); then
  echo "$program: test hooks built in: ${found[*]}" >&2
  exit 1
fi
if [[ $expected == present ]] && ((${#missing[@]})); then
  echo "$program: test hooks missing: ${missing[*]}" >&2
  exit 1
fi
echo "$program: test hooks $expected ($(IFS=,; echo "${markers[*]}"))"
