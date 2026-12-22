#!/bin/sh
# Syntax-check one generated .cpp the way compiler-1018/cases.ps1 does:
#   selem_check.sh out-selem/<case>/<file>.dil.cpp
# Includes come from the repo root and out-selem/_inc (the generated controls),
# plus the case's own directory.
root=.
here=$root/tests/regress/compiler-1018-p2
clang="$HOME"/AppData/Local/Android/Sdk/ndk/27.0.12077973/toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe
"$clang" --target=aarch64-linux-android24 -fsyntax-only -std=c++17 \
    -fno-exceptions -fno-rtti -Wall -Wextra \
    -I"$root" -I"$here/out-selem/_inc" -I"$(dirname "$1")" "$1"
