#!/usr/bin/env bash
# The Linux / macOS counterpart of dtest-run.ps1: builds and runs one dil::test screen suite from a folder of tests/.
# Where the .ps1 compiles with cl.exe and a hand-kept source list, this writes a one-test CMake project that calls
# dil_add_test() (the platform's sources, the controls and dilc's output come with it) and builds that.
#
#   tests/regress/dtest-run.sh --dir <folder under tests/> --dil <file.dil>... --cpp <file.cpp>... [--style S] [--accessibility]
#
# Called by the *-dtest.sh ports tools/linux/ps1sh.py writes for the scripts that call dtest-run.ps1.
# Environment: DTEST_ARCH (default this machine's), DTEST_REBUILD=1, DTEST_ARGS (the test program's arguments).
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
dir='' dils=() cpps=() style=material acc=0
while [ $# -gt 0 ]; do
    case "$1" in
        --dir) dir="$2"; shift 2 ;;
        --dil) dils+=("$2"); shift 2 ;;
        --cpp) cpps+=("$2"); shift 2 ;;
        --style) style="$2"; shift 2 ;;
        --accessibility) acc=1; shift ;;
        *) echo "dtest-run.sh: unknown option $1" >&2; exit 64 ;;
    esac
done
[ -n "$dir" ] && [ ${#dils[@]} -gt 0 ] && [ ${#cpps[@]} -gt 0 ] || { echo "dtest-run.sh: --dir, --dil and --cpp are required" >&2; exit 64; }

arch="${DTEST_ARCH:-$(uname -m)}"
suffix=""; [ "$arch" = "$(uname -m)" ] || suffix="-$arch"
# The .ps1 form, relative to tests/regress: '..\folder' is tests/folder, a bare 'folder' is tests/regress/folder.
case "$dir" in
    ../*) dir="${dir#../}" ;;
    regress/*) ;;
    *) [ -d "$root/tests/regress/$dir" ] && dir="regress/$dir" ;;
esac
here="$root/tests/$dir"
dkey="${dir//\//-}"
# A full path (an app's own folder, outside tests/): its last part names it.
case "$dir" in /*) here="$dir"; dkey="$(basename "$dir")" ;; esac
probe="$(basename "${dils[0]}" .dil)"
tag=""; [ "$style" = material ] || tag="-$style"
work="$root/build/dtest-$dkey-$probe$tag$suffix"
name="${probe//-/_}_dtest"
for f in "${dils[@]}" "${cpps[@]}"; do
    [ -f "$here/$f" ] || { echo "dtest-run.sh: no $here/$f" >&2; exit 1; }
done
[ "${DTEST_REBUILD:-0}" = 0 ] || rm -rf "$work"
mkdir -p "$work/proj"

opts=""; [ $acc = 0 ] || opts="    ACCESSIBILITY"
src="" dilq=""
for f in "${cpps[@]}"; do src="$src \"$here/$f\""; done
for f in "${dils[@]}"; do dilq="$dilq \"$here/$f\""; done
cat > "$work/proj/CMakeLists.txt" <<EOF
cmake_minimum_required(VERSION 3.22)
project(${name} CXX C)
set(REPO "$root")
include("\${REPO}/dil/CMakeLists.txt")
include("\${REPO}/dil/test/dil_test.cmake")
dil_add_test(${name}
    SOURCES $src
    DIL $dilq
    DIL_STYLE $style
$opts
    LABELS dil)
EOF

cfg=(-S "$work/proj" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release)
if [ "$(uname -s)" = Darwin ]; then cfg+=(-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++)
else cfg+=(-DCMAKE_TOOLCHAIN_FILE="$root/tools/linux/test-toolchain.cmake" -DDIL_LINUX_ARCH="$arch"); fi

# Picture checks draw through EGL with no window, on Mesa's software rasteriser (see tests/dil-test.sh).
export LIBGL_ALWAYS_SOFTWARE=1
# The suites write scratch files to %TEMP% on Windows.
export TEMP="$work" TMPDIR="$work"

out="$(cmake "${cfg[@]}" 2>&1)" || { echo "$out" | tail -30; echo "dtest: the test did not configure"; exit 1; }
out="$(cmake --build "$work/build" 2>&1)" || { echo "$out" | grep -E 'error|undefined' | head -30; echo "dtest: the test did not build"; exit 1; }

# ctest sets the emulator for another architecture and runs from the folder the CMake suites run from.
cd "$work/build" || exit 1
ctest -L dil -V --output-on-failure > "$work/ctest.log" 2>&1; rc=$?
sed -E 's/^[0-9]+: //' "$work/ctest.log"
exit $rc
