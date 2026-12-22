#!/bin/sh
# Compiles one probe .dil under a style and prints dilc's errors.
# usage: ./run.sh cases/api_x.dil [style]
st=${2:-material}
mkdir -p out
build/dilc/bin/dilc.exe "$1" -o out --controls dil/controls --style "$st" 2>&1
