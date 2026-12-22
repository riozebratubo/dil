#!/bin/sh
# Runs dilc over every .dil of samples/stateguide, as the build does, and prints only the diagnostics.
cd . || exit 1
out=build/arm64-v8a-stateguide/gen
for f in samples/stateguide/ui/*.dil; do
  build/dilc/bin/dilc.exe "$f" -o "$out" --namespace ui --controls dil/controls --style material \
    --requests samples/stateguide/stateguide.req --request-namespace req --routes samples/stateguide/ui/stateguide.nav 2>&1 | grep -v '^dilc: route' 
done
