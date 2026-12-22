#!/usr/bin/env bash
# Fetch the pinned LLVM release that DILdbg drives (an official LLVM Windows tarball). Only the LLDB parts and the line-table dump tools are
# kept, in dil/third_party/lldb/ (or lldb-<version>/ for a version other than the
# pinned one, to compare).
#
#   tools/dil-debugger/fetch_llvm.sh             # the pinned version
#   tools/dil-debugger/fetch_llvm.sh 20.1.8      # another, into dil/third_party/lldb-20.1.8
#   DIL_LLDB_DAP=<path to lldb-dap.exe>          # overrides the location at run time
set -euo pipefail
PINNED=21.1.8
VER="${1:-$PINNED}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
if [ "$VER" = "$PINNED" ]; then DEST="$ROOT/dil/third_party/lldb"; else DEST="$ROOT/dil/third_party/lldb-$VER"; fi
DL="$ROOT/dil/third_party/lldb-download"
NAME="clang+llvm-$VER-x86_64-pc-windows-msvc"
URL="https://github.com/llvm/llvm-project/releases/download/llvmorg-$VER/$NAME.tar.xz"

if [ -f "$DEST/VERSION" ]; then echo "already there: $DEST"; exit 0; fi
mkdir -p "$DL" "$DEST"
if [ ! -f "$DL/$NAME.tar.xz" ]; then
  curl -L --fail -o "$DL/$NAME.tar.xz.part" "$URL"
  mv "$DL/$NAME.tar.xz.part" "$DL/$NAME.tar.xz"
fi
# Keep: lldb*, liblldb, the python package lldb loads, and the dump tools.
tar -xJf "$DL/$NAME.tar.xz" -C "$DL" \
  --wildcards "$NAME/bin/lldb*" "$NAME/bin/liblldb*" \
  "$NAME/bin/llvm-pdbutil.exe" "$NAME/bin/llvm-dwarfdump.exe" "$NAME/bin/llvm-symbolizer.exe" \
  "$NAME/bin/llvm-readobj.exe" \
  "$NAME/lib/site-packages/*" "$NAME/LICENSE.TXT" 2>/dev/null || true
cp -r "$DL/$NAME/." "$DEST/"
rm -rf "$DL/$NAME"

# The release's liblldb.dll imports a pythonXY.dll (LLDB's script interpreter,
# which the DIL formatters in dil/debug/dil_lldb.py need). The official
# embeddable Python of that version goes beside it, flat in bin/: its DLL, the
# .pyd modules and the zipped stdlib, which Python finds beside its DLL with no
# PYTHONHOME. (In a python/ folder only the stdlib zip finds itself; lldb's own
# module then fails on `import uuid`.)
PYDLL="$("$DEST/bin/llvm-readobj.exe" --coff-imports "$DEST/bin/liblldb.dll" | sed -n 's/.*Name: \(python3[0-9]*\.dll\).*/\1/p' | head -1)"
case "$PYDLL" in
  python310.dll) PYVER=3.10.11 ;;
  python311.dll) PYVER=3.11.9 ;;
  python312.dll) PYVER=3.12.10 ;;
  python313.dll) PYVER=3.13.7 ;;
  *) echo "liblldb.dll imports no Python we know: '$PYDLL'" >&2; exit 1 ;;
esac
PYZIP="python-$PYVER-embed-amd64.zip"
if [ ! -f "$DL/$PYZIP" ]; then
  curl -L --fail -o "$DL/$PYZIP.part" "https://www.python.org/ftp/python/$PYVER/$PYZIP"
  mv "$DL/$PYZIP.part" "$DL/$PYZIP"
fi
mkdir -p "$DEST/python"
unzip -o -q "$DL/$PYZIP" -d "$DEST/python"
cp "$DEST/python/"*.dll "$DEST/python/"*.pyd "$DEST/python/"python3*.zip "$DEST/bin/"
echo "$VER" > "$DEST/VERSION"
echo "LLDB $VER with Python $PYVER -> $DEST"
