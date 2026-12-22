#!/usr/bin/env bash
# Hand-written port of s1-dtest.ps1, with its defaults (s1_screen.dil, s1_dtest.cpp, material). tools/linux/ps1sh.py cannot follow
# the script's type literal and `-Dilc` parameter, so regen-dtest-ports.sh leaves this file alone.
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../../../../../../tools/linux/dtest-lib.sh"
exec "$DTEST_ROOT/tests/regress/dtest-run.sh" --dir regress/compiler-1019/s1/fix/dtest --dil s1_screen.dil --cpp s1_dtest.cpp
