#!/usr/bin/env bash
# dilc's own checks on Linux: the compiler cases, the doc-examples check, and the .req / .qry
# front-end error tests.
#
#   tools/linux/dilc-tests.sh [--only cases|docs|frontend] [-q]
#
#   cases     tests/*/cases                                   tools/linux/dilc_cases.py (the cases.ps1 protocol)
#   docs      every example in dil/README.md and README.md      tools/linux/doc_examples.py (doc-examples.ps1)
#   frontend  req-error-test.ps1, qry-error-test.ps1, qry-element-error-test.ps1, run unchanged under PowerShell 7
#             (tools/linux/pwsh.sh fetches it once); build/dilc-host/dilc.exe is pointed at build/dilc/bin/dilc
#             for them, since that is where they look.
# Exit code: the number of parts that failed.
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$root"
only='' quiet=()
while [ $# -gt 0 ]; do
    case "$1" in
        --only) only="$2"; shift 2 ;;
        -q) quiet=(-q); shift ;;
        *) echo "dilc-tests.sh: unknown option $1" >&2; exit 64 ;;
    esac
done
[ -x build/dilc/bin/dilc ] || ./build.sh --tools >/dev/null || exit 1
mkdir -p build/dtlogs
failed=0 rows=()
part() {   # name command...
    local name="$1"; shift
    [ -z "$only" ] || [ "$only" = "$name" ] || return 0
    echo "=== $name"
    if "$@" > "build/dtlogs/dilc-$name.log" 2>&1; then rows+=("$(printf '%-10s pass  %s' "$name" "$(tail -1 "build/dtlogs/dilc-$name.log")")")
    else rows+=("$(printf '%-10s FAIL  %s (build/dtlogs/dilc-%s.log)' "$name" "$(tail -1 "build/dtlogs/dilc-$name.log")" "$name")"); failed=$((failed+1)); fi
}
frontend() {
    mkdir -p build/dilc-host
    ln -sfn ../dilc/bin/dilc build/dilc-host/dilc.exe
    local rc=0 s
    for s in tests/net-req/req-error-test.ps1 tests/qry-core/qry-error-test.ps1 tests/qry-core/qry-element-error-test.ps1; do
        echo "--- $s"
        tools/linux/pwsh.sh -File "$s" || rc=1
    done
    return $rc
}
part cases python3 tools/linux/dilc_cases.py ${quiet[@]+"${quiet[@]}"}
part docs python3 tools/linux/doc_examples.py ${quiet[@]+"${quiet[@]}"}
part frontend frontend
echo
printf '%s\n' "${rows[@]}"
exit $failed
