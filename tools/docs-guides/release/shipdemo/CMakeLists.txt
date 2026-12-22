#
# shipdemo -- the release checklist of docs/RELEASE.md, as a project that builds.
#
# samples/blank plus what a shipping app adds: a version in project(), a
# launcher icon (res/), a .po catalog compiled into the app, and a header that
# hands the version to the UI. Built by tools/docs-guides/release/verify.ps1.
#
cmake_minimum_required(VERSION 3.22)
project(shipdemo VERSION 1.2.3 LANGUAGES CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../../../dil/CMakeLists.txt)

# The version lives in project(VERSION) and nowhere else: dil_app() writes it
# into the APK (versionName 1.2.3, versionCode 10203) and the Windows version
# resource; this header gives it to the app's own "About" line.
dil_version_code(SHIPDEMO_VERSION_CODE "${PROJECT_VERSION}")
set(_gen_dir "${CMAKE_CURRENT_BINARY_DIR}/shipdemo_gen")
file(WRITE "${_gen_dir}/shipdemo_version.h.tmp"
    "// Generated from project(VERSION). Do not edit.\n"
    "#pragma once\n"
    "#define SHIPDEMO_VERSION \"${PROJECT_VERSION}\"\n"
    "#define SHIPDEMO_VERSION_CODE ${SHIPDEMO_VERSION_CODE}\n")
configure_file("${_gen_dir}/shipdemo_version.h.tmp" "${_gen_dir}/shipdemo_version.h" COPYONLY)

# TRANSLATIONS: one catalog per language -- dilc --compile-catalog turns each
# <lang>.po into a table compiled into the app, which registers itself with
# dil::i18n at start-up.
# TARGET_SDK pins targetSdkVersion, so the APK does not change with the newest
# platform a machine has installed (build.ps1 -TargetSdk overrides it).
dil_app(
    TARGET_SDK   35
    SOURCES      main.cpp
    INCLUDES     "${_gen_dir}"
    DIL          ${CMAKE_CURRENT_SOURCE_DIR}/shipdemo.dil
    TRANSLATIONS ${CMAKE_CURRENT_SOURCE_DIR}/i18n/fr.po
                 ${CMAKE_CURRENT_SOURCE_DIR}/i18n/pt_BR.po)
