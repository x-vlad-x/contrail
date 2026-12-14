#!/usr/bin/env bash
# Fails unless a built Contrail program has the hardening gtk-ui/CMakeLists.txt asks for: a position-independent
# executable (PIE), its relocations read-only once it has started (RELRO and BIND_NOW), the stack protector
# (__stack_chk_fail) and FORTIFY_SOURCE (glibc's checked __*_chk functions). readelf reads any architecture.
#   tools/check-hardening.sh PROGRAM
set -euo pipefail
export LC_ALL=C
program=${1:?usage: $0 PROGRAM}
dynamic=$(readelf -W --program-headers --dynamic "$program")
imports=$(readelf -W --dyn-syms "$program" | awk '$7 == "UND" { sub(/@.*/, "", $8); print $8 }')
missing=()
grep -Eq 'FLAGS_1\).*\<PIE\>' <<<"$dynamic" || missing+=(PIE)
grep -q GNU_RELRO <<<"$dynamic" || missing+=(RELRO)
grep -q BIND_NOW <<<"$dynamic" || missing+=(BIND_NOW)
grep -qx __stack_chk_fail <<<"$imports" || missing+=(stack-protector)
fortified=$(grep -c '^__.*_chk$' <<<"$imports" || true)
((fortified)) || missing+=(FORTIFY_SOURCE)
if ((${#missing[@]})); then
  echo "$program: no ${missing[*]}" >&2
  exit 1
fi
echo "$program: PIE, RELRO, BIND_NOW, stack protector, FORTIFY_SOURCE ($fortified checked functions)"
