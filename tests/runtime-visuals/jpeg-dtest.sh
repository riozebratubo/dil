#!/usr/bin/env bash
# The Linux port of jpeg-dtest.ps1, written by hand: the PowerShell makes its four pictures with
# System.Drawing; here make-jpegs.py makes the same four with Pillow (libjpeg encodes them and decodes the
# reference instead of GDI+). The rest is the script's: the decoder, the suite, run from the scratch directory.
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../../tools/linux/dtest-lib.sh"
dtest_begin jpeg-dtest jpeg-dtest material
dtest_py @here/make-jpegs.py @work
dtest_sources @here/jpeg_dtest.cpp @root/dil/runtime/dil_jpeg.cpp @root/dil/runtime/dil_log.cpp \
    @root/dil/runtime/dil_after.cpp @root/dil/test/dil_test.cpp @root/dil/test/dil_test_loop.cpp \
    @root/dil/test/dil_test_main.cpp @root/dil/test/dil_test_host.cpp --
dtest_flags -I@root
dtest_build
dtest_run @work
