// qt2dil's CMake reader (dil/convert/qt2dil_cmake.cpp) against CMake's own rules, review
// 2026-11-07: an empty quoted operand was rewritten to "0" (so `"${X}" STREQUAL ""` was
// true for X = 0 and `"${X}" STREQUAL "0"` for an empty X), get_filename_component's NAME_WE
// and EXT cut at the last dot (CMake: the first), list(GET) with a negative index gave "",
// and a directory that add_subdirectory()s itself recursed without a limit.
//
//   .\dil\convert\compat-tests\compat-variant-test.ps1   (builds and runs this too)
//
// Usage: cmake-eval-test <scratch directory>
#include "dil/convert/qt2dil_cmake.h"

#include <cstdio>
#include <fstream>
#include <string>

namespace {

int g_failed = 0;

void expect(bool ok, const char* what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_failed;
}

std::string eval(const std::filesystem::path& dir, const std::string& text, const char* var = "RES")
{
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "CMakeLists.txt", std::ios::binary) << text;
    bool ok = false;
    auto info = qt2dil::read_cmake(dir, ok);
    return ok ? info.vars[var] : std::string("<no CMakeLists.txt>");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
        return 2;
    const std::filesystem::path root = argv[1];

    expect(eval(root / "cond",
                "set(ZERO \"0\")\nset(EMPTY \"\")\n"
                "if(\"${ZERO}\" STREQUAL \"\")\n  list(APPEND RES zero_eq_empty)\nendif()\n"
                "if(\"${EMPTY}\" STREQUAL \"0\")\n  list(APPEND RES empty_eq_zero)\nendif()\n"
                "if(NOT \"${ZERO}\" STREQUAL \"\")\n  list(APPEND RES nonempty)\nendif()\n"
                "if(\"${EMPTY}\" STREQUAL \"\")\n  list(APPEND RES both_empty)\nendif()\n"
                "if(\"${EMPTY}\")\n  list(APPEND RES empty_true)\nendif()\n") == "nonempty;both_empty",
           "quoted empty operands compare as empty strings, not as \"0\"");

    expect(eval(root / "fname",
                "get_filename_component(NW \"a/foo.tar.gz\" NAME_WE)\n"
                "get_filename_component(EX \"a/foo.tar.gz\" EXT)\n"
                "get_filename_component(NW2 \"a/foo\" NAME_WE)\n"
                "get_filename_component(EX2 \"a/foo\" EXT)\n"
                "set(RES \"${NW}|${EX}|${NW2}|${EX2}\")\n") == "foo|.tar.gz|foo|",
           "NAME_WE and EXT cut at the first dot");

    expect(eval(root / "lget",
                "set(L a;b;c)\nlist(GET L -1 LAST)\nlist(GET L 0 -2 TWO)\nlist(GET L 7 NONE)\n"
                "set(RES \"${LAST}|${TWO}|${NONE}\")\n") == "c|a;b|",
           "list(GET) takes negative and several indexes");

    expect(eval(root / "loop", "project(L)\nadd_subdirectory(.)\nset(RES done)\n") == "done",
           "a directory that adds itself ends");

    std::printf("%s\n", g_failed ? "FAILED" : "all passed");
    return g_failed ? 1 : 0;
}
