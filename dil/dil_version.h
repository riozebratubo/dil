// DIL's version, in one place.
//
// Both halves of DIL read this file: the device runtime through dil.h, and dilc,
// which stamps the number into every file it generates. The generated file then
// checks its stamp against the runtime headers it is being compiled with, so a
// header left behind by an older compiler is a compile error rather than a
// puzzle at run time.
//
// A version is major.minor.patch ("1.0.0") or major.minor.patch.build
// ("1.0.0.1"); a three-part one has build 0, and compares equal to the same
// version with ".0" (dil-install.cmake checks a tag against this string that
// way, so tag 1.0.0.0 installs a tree saying "1.0.0"). Give the string three
// parts when BUILD is 0 and four otherwise.
//
// The encoding is major * 1000000 + minor * 10000 + patch * 100 + build, which
// compares with `<` the way a person reads it: minor, patch and build must each
// be under 100. (1.0.0 used major * 10000 + minor * 100 + patch, giving 10000;
// every version since is larger, so an older stamp still compares correctly.)
#pragma once

#define DIL_VERSION_MAJOR 1
#define DIL_VERSION_MINOR 0
#define DIL_VERSION_PATCH 0
#define DIL_VERSION_BUILD 7

#define DIL_VERSION_HEX (DIL_VERSION_MAJOR * 1000000 + DIL_VERSION_MINOR * 10000 + \
                         DIL_VERSION_PATCH * 100 + DIL_VERSION_BUILD)
#define DIL_VERSION_STRING "1.0.0.7"

static_assert(DIL_VERSION_MINOR < 100 && DIL_VERSION_PATCH < 100 && DIL_VERSION_BUILD < 100,
              "dil_version.h: minor, patch and build are each under 100 (DIL_VERSION_HEX)");
