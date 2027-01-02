# Splitter's tests (docs/TESTING.md): a desktop CMake project of its own, next
# to the app and never part of its APK. tests\dil-test.ps1 finds it by its
# dil_add_test() calls; by hand:
#
#   cmake -S samples/testingguide/tests -B build/testingguide-tests -A x64
#   cmake --build build/testingguide-tests --config Release
#   ctest --test-dir build/testingguide-tests -C Release -L dil
#
cmake_minimum_required(VERSION 3.22)
project(testingguide_tests CXX C)

get_filename_component(APP  "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
# DIL's checkout (find-dil.cmake, looked for upwards so that the app can be moved; the checkout
# only: a suite builds against its working tree)
set(FIND_DIL_NO_USE ON)
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../.. ../../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
set(REPO "${DIL_ROOT}")

# dilc and dil_add_ui(), as any app has them; it includes dil_test.cmake too.
include("${REPO}/dil/CMakeLists.txt")

# ---- steps 1-2: the arithmetic, alone ------------------------------------------
dil_add_test(split_test
    SOURCES  split_test.cpp "${APP}/src/split.cpp"
    INCLUDES "${APP}/src")

# ---- step 3: code that waits on a fake server -----------------------------------
dil_add_test(rates_test
    SOURCES  rates_test.cpp "${APP}/src/rates.cpp" "${APP}/src/split.cpp"
    INCLUDES "${APP}/src")

# ---- step 4: the database, on :memory: ------------------------------------------
# dil_add_queries() compiles bills.qry and links dil::sql (and SQLite) -- no
# screen needed: a test without DIL links fine against dil_test_base.
dil_add_test(history_test
    SOURCES  history_test.cpp "${APP}/src/app_state.cpp" "${APP}/src/split.cpp"
    INCLUDES "${APP}/src")
dil_add_queries(history_test "${APP}/bills.qry")

# ---- steps 5-6: the screen from C++, and its pictures ----------------------------
dil_add_test(screen_test
    SOURCES  screen_test.cpp "${APP}/src/app_state.cpp" "${APP}/src/split.cpp"
    INCLUDES "${APP}/src"
    DIL      "${APP}/splitter.dil")
dil_add_queries(screen_test "${APP}/bills.qry")

# ---- step 7: the screen from DIL, as a TestCase ----------------------------------
dil_add_test(splitter_dil_test
    SOURCES  "${APP}/src/app_state.cpp" "${APP}/src/split.cpp"
    INCLUDES "${APP}/src"
    DIL      "${APP}/splitter.dil" "${CMAKE_CURRENT_LIST_DIR}/splitter.test.dil")
dil_add_queries(splitter_dil_test "${APP}/bills.qry")
