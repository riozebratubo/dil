# dilc review 2026-10-19, fix round, area reqnav: tests/controls-nav/navtest built
# against build\fix1019-reqnav\dilc.exe instead of build\dilc (which the fix
# agents must not touch). Configure with -DDIL_PREBUILT_DILC=ON; DILC_EXE is
# set after dil/CMakeLists.txt so dil_add_test() runs this dilc.
#   pwsh -File tests\regress\compiler-1019\reqnav\fix\run-all-fix.ps1 (its last step)
cmake_minimum_required(VERSION 3.22)
project(dil_navtest_fix1019 CXX)
get_filename_component(R "${CMAKE_CURRENT_LIST_DIR}/../../../../../.." ABSOLUTE)
include("${R}/dil/CMakeLists.txt")
# That round's dilc is gone once the round is over: the suite then runs the
# canonical one dil/CMakeLists.txt set (the full sweep found it pointing at a
# missing file, 2026-10-21). Only on request (-DDIL_FIX1019_DILC=ON): the
# round's dilc left in build\ is older than the options dil_add_test() now
# passes (dilc: unknown option --no-tips, 2026-11-25).
option(DIL_FIX1019_DILC "build with the 2026-10-19 fix round's own dilc" OFF)
if(DIL_FIX1019_DILC AND EXISTS "${R}/build/fix1019-reqnav/dilc.exe")
    set(DILC_EXE "${R}/build/fix1019-reqnav/dilc.exe")
endif()
set(N "${R}/tests/controls-nav/navtest")
dil_add_test(navtest
    SOURCES "${N}/navtest_test.cpp"
    DIL     "${N}/pages.dil"
            "${N}/shell.dil"
            "${N}/persist_shell.dil"
            "${N}/split_shell.dil"
            "${N}/window_shell.dil"
    ROUTES  "${N}/routes.nav"
    LINKS   "myapp:" "https://example.com/app")
