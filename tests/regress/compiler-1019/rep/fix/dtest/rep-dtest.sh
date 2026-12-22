#!/usr/bin/env bash
# Hand-written port of rep-dtest.ps1, with its defaults (rep_screen.dil, rep_dtest.cpp, material). tools/linux/ps1sh.py cannot follow
# the script's type literal and `-Dilc` parameter, so regen-dtest-ports.sh leaves this file alone.
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../../../../../../tools/linux/dtest-lib.sh"
exec "$DTEST_ROOT/tests/regress/dtest-run.sh" --dir regress/compiler-1019/rep/fix/dtest --dil rep_screen.dil --cpp rep_dtest.cpp
