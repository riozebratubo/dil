#!/usr/bin/env bash
# Hand-written port of tests/regress/combo-current-1122/combo-current-dtest.ps1 (tools/linux/ps1sh.py cannot follow its
# loop over the styles and exits 2, so regen-dtest-ports.sh leaves this file alone). Arguments: the styles (all).
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
[ $# -gt 0 ] || set -- fluent cupertino material materialyou simple material2
mkdir -p "$here/shots"
fail=0
for s in "$@"; do
    COMBO_SHOT_STYLE="$s" "$here/../dtest-run.sh" --dir combo-current-1122 --dil combo-current-probe.dil \
        --cpp combo_current_dtest.cpp --style "$s" || fail=$((fail + 1))
done
exit "$fail"
