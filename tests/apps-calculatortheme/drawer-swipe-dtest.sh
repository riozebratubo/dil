#!/usr/bin/env bash
# Hand-written port of drawer-swipe-dtest.ps1, with its defaults (the probe screen, material; not -App, which also builds samples/calculatortheme with its include path). tools/linux/ps1sh.py cannot follow
# the script's `-Style`/`-App` parameters, so regen-dtest-ports.sh leaves this file alone.
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../../tools/linux/dtest-lib.sh"
exec "$DTEST_ROOT/tests/regress/dtest-run.sh" --dir apps-calculatortheme --dil drawer-swipe-probe.dil --cpp drawer_swipe_dtest.cpp
