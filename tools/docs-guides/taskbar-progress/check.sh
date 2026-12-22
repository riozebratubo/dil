#!/bin/sh
# docs/TASKBAR_PROGRESS.md: compiles every example the guide shows.
#
#   ok_*.dil   must compile with --module taskbar (what dil_app TASKBAR_PROGRESS passes)
#   err_*.dil  must fail, and the error is printed for the guide to quote
#   ok_copy_job.dil once more WITHOUT the module: the "add TASKBAR_PROGRESS" error
#   cpp_worker.cpp: syntax-checked against the DIL headers (nothing is built)
#
# Run from anywhere: sh tools/docs-guides/taskbar-progress/check.sh
cd "$(dirname "$0")/../../.." || exit 1
dilc=build/dilc/bin/dilc.exe
here=tools/docs-guides/taskbar-progress
out=$here/out
fail=0
for f in $here/cases/ok_*.dil; do
  if "$dilc" "$f" -o "$out" --namespace ui --controls dil/controls --module taskbar >"$out.log" 2>&1; then
    echo "ok    $(basename "$f")"
  else
    echo "FAIL  $(basename "$f")"; cat "$out.log"; fail=1
  fi
done
for f in $here/cases/err_*.dil; do
  if "$dilc" "$f" -o "$out" --namespace ui --controls dil/controls --module taskbar >"$out.log" 2>&1; then
    echo "FAIL  $(basename "$f") compiled, but should not"; fail=1
  else
    echo "ok    $(basename "$f") fails:"; grep "error" "$out.log" | sed 's/^/        /'
  fi
done
if "$dilc" $here/cases/ok_copy_job.dil -o "$out" --namespace ui --controls dil/controls >"$out.log" 2>&1; then
  echo "FAIL  ok_copy_job.dil without the module compiled"; fail=1
else
  echo "ok    without TASKBAR_PROGRESS:"; grep "error" "$out.log" | head -1 | sed 's/^/        /'
fi
clang=$(command -v clang++ || echo "/c/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/Llvm/x64/bin/clang++.exe")
if "$clang" -std=c++17 -fsyntax-only -I. -Idil/third_party $here/cpp_worker.cpp >"$out.log" 2>&1; then
  echo "ok    cpp_worker.cpp"
else
  echo "FAIL  cpp_worker.cpp"; cat "$out.log"; fail=1
fi
exit $fail
