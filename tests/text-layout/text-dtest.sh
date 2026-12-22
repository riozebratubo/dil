#!/usr/bin/env bash
# Hand-written port of tests/text-layout/text-dtest.ps1 (tools/linux/ps1sh.py cannot follow its cl.exe/vcvars script
# and exits 2, so regen-dtest-ports.sh leaves this file alone). Keep it in step with the .ps1's source list.
#   DTEST_BIDI=1   the -Bidi switch: TEXT bidi only, without HarfBuzz shaping (the default has shaping)
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../../tools/linux/dtest-lib.sh"
name=text-dtest; [ "${DTEST_BIDI:-0}" = 0 ] || name=text-dtest-bidi
dtest_begin "$name" "$name" material
srcs=(
    @here/text_dtest.cpp
    @root/dil/render/dil_font.cpp @root/dil/render/dil_draw.cpp
    @root/dil/render/dil_textcx.cpp @root/dil/render/dil_bidi.cpp
    @root/dil/runtime/dil_log.cpp
    @root/dil/test/dil_test.cpp @root/dil/test/dil_test_main.cpp
    @root/dil/render/dil_hyphen.cpp @root/dil/render/hyph/dil_hy_en.cpp @root/dil/render/hyph/dil_hy_de.cpp
)
flags=(-DDIL_TEXT_BIDI=1 -DDIL_TEXT_HYPHEN=1 -I@root)
if [ "${DTEST_BIDI:-0}" = 0 ]; then
    flags+=(-DDIL_TEXT_SHAPING=1 -I@root/dil/third_party/harfbuzz)
    srcs+=(@root/dil/third_party/harfbuzz/dil_harfbuzz.cc)
fi
dtest_sources "${srcs[@]}" --
dtest_flags "${flags[@]}"
dtest_build
dtest_run
