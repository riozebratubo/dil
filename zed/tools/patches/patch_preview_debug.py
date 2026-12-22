#!/usr/bin/env python3
"""One-off: DIL_PREVIEW_DEBUG_INFO (cache option or environment variable) makes
dil/CMakeLists.txt build the desktop preview with /Zi /Od and a PDB, so a
debugger (Zed's, via CodeLLDB) can step through it. Off by default: nothing
changes for a build that does not ask. Idempotent."""
import os

p = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "dil", "CMakeLists.txt")
raw = open(p, encoding="utf8", newline="").read()
crlf = "\r\n" in raw
s = raw.replace("\r\n", "\n")
if "DIL_PREVIEW_DEBUG_INFO" in s:
    print("already patched")
    raise SystemExit(0)

old = '    set(_dir "${CMAKE_BINARY_DIR}/dil-preview")\n\n    ExternalProject_Add(dil_preview_host'
assert old in s
new = '''    set(_dir "${CMAKE_BINARY_DIR}/dil-preview")

    # DIL_PREVIEW_DEBUG_INFO=ON (or the environment variable of that name): build the
    # preview unoptimised with a PDB, for stepping through it in a debugger
    # (zed/README.md). Off by default; the Release flags are otherwise untouched.
    set(_dbg_args "")
    if(DIL_PREVIEW_DEBUG_INFO OR "$ENV{DIL_PREVIEW_DEBUG_INFO}")
        set(_dbg_args "-DCMAKE_CXX_FLAGS_RELEASE=/Zi /Od /MD /DNDEBUG"
                      "-DCMAKE_EXE_LINKER_FLAGS_RELEASE=/DEBUG /INCREMENTAL:NO"
                      "-DCMAKE_SHARED_LINKER_FLAGS_RELEASE=/DEBUG /INCREMENTAL:NO")
    endif()

    ExternalProject_Add(dil_preview_host'''
s = s.replace(old, new, 1)
old2 = "                         ${_pdfium_args}\n        BUILD_COMMAND   \"${DIL_HOST_CMAKE}\" --build <BINARY_DIR> --config Release"
assert old2 in s
s = s.replace(old2, "                         ${_pdfium_args}\n                         ${_dbg_args}\n        BUILD_COMMAND   \"${DIL_HOST_CMAKE}\" --build <BINARY_DIR> --config Release", 1)
open(p, "w", encoding="utf8", newline="").write(s.replace("\n", "\r\n") if crlf else s)
print("patched")
