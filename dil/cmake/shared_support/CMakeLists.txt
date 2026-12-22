# One shared dil_support, built from the recipe a project wrote
# (dil/cmake/dil_shared_support.cmake): every project with the same flags links
# the library this makes instead of compiling its own. Two drivers:
#
#   tests\harness\cmake-suite.ps1, for the test suites, one key at a time:
#     cmake -S dil/cmake/shared_support -B build/dt-support/<key>/build -DDIL_SS_RECIPE=build/dt-support/<key>/recipe.cmake
#     cmake --build build/dt-support/<key>/build --config Release
#   dil_shared_support.cmake itself, at an app's configure, when the app builds
#   against an installed DIL version (DIL_SHARED_SUPPORT_BUILD, set by dil-use.cmake):
#   the same two steps under <DIL_HOME>/<version>/support/<key>/, with the
#   app's toolchain file and its variables (DIL_SS_TOOLCHAIN_VARS).
#
# The recipe names the generator and compiler the projects used; this is
# configured with the same, or the objects would not be theirs. It lives under
# dil/ so that an installed version carries the builder its recipes are for.
cmake_minimum_required(VERSION 3.22)
if(NOT DIL_SS_RECIPE OR NOT EXISTS "${DIL_SS_RECIPE}")
    message(FATAL_ERROR "DIL_SS_RECIPE: the recipe.cmake a project wrote (dil/cmake/dil_shared_support.cmake)")
endif()
include("${DIL_SS_RECIPE}")
if(NOT CMAKE_GENERATOR STREQUAL DIL_SS_VAR_CMAKE_GENERATOR)
    message(FATAL_ERROR "the recipe was written by '${DIL_SS_VAR_CMAKE_GENERATOR}', not '${CMAKE_GENERATOR}'")
endif()
project(dil_shared_support C CXX)
# Objective-C++ (the Cocoa and UIKit layers) only where the recipe has some.
if(DIL_SS_SOURCES MATCHES "\\.mm(;|$)")
    enable_language(OBJCXX)
endif()
if(NOT CMAKE_CXX_COMPILER STREQUAL DIL_SS_VAR_CMAKE_CXX_COMPILER)
    message(FATAL_ERROR "the recipe was written with ${DIL_SS_VAR_CMAKE_CXX_COMPILER}, not ${CMAKE_CXX_COMPILER}")
endif()

# The projects' own flags, before the target is made.
foreach(_v CMAKE_CXX_FLAGS CMAKE_CXX_FLAGS_RELEASE CMAKE_CXX_FLAGS_DEBUG CMAKE_CXX_FLAGS_RELWITHDEBINFO
           CMAKE_CXX_FLAGS_MINSIZEREL CMAKE_C_FLAGS CMAKE_C_FLAGS_RELEASE CMAKE_C_FLAGS_DEBUG
           CMAKE_C_FLAGS_RELWITHDEBINFO CMAKE_C_FLAGS_MINSIZEREL)
    if(DEFINED DIL_SS_VAR_${_v})   # MINSIZEREL's only when the project had them
        set(${_v} "${DIL_SS_VAR_${_v}}")
    endif()
endforeach()

get_filename_component(_key_dir "${DIL_SS_RECIPE}" DIRECTORY)

if(DIL_SS_KIND STREQUAL "controls")
    # The shipped controls: dilc as the projects run it, into <key>/gen, which
    # they include; compiled as their target would, into dil_controls.
    set(_lib dil_controls)
    set(_gen "${_key_dir}/gen")
    file(MAKE_DIRECTORY "${_gen}")
    set(_srcs "")
    set(_hdrs "")
    set(_stamps "")
    foreach(_c IN LISTS DIL_SS_CONTROLS)
        get_filename_component(_name "${_c}" NAME)
        string(REGEX REPLACE "\\.dil$" "" _stem "${_name}")
        # A stamp is what the command makes: dilc leaves a file whose text did
        # not change alone, so the .h and .cpp stay older than what they are
        # made from, and every project of the key, one after another, would
        # run all of dilc again on every build.
        add_custom_command(
            OUTPUT     "${_gen}/${_stem}.dil.stamp"
            BYPRODUCTS "${_gen}/${_stem}.dil.h" "${_gen}/${_stem}.dil.cpp"
            COMMAND "${DIL_SS_DILC}" "${_c}" -o "${_gen}" --namespace "${DIL_SS_NAMESPACE}" ${DIL_SS_DILC_ARGS}
            COMMAND "${CMAKE_COMMAND}" -E touch "${_gen}/${_stem}.dil.stamp"
            DEPENDS "${_c}" ${DIL_SS_CONTROLS} "${DIL_SS_DILC}"
            COMMENT "dilc ${_name}"
            VERBATIM)
        list(APPEND _srcs "${_gen}/${_stem}.dil.cpp")
        list(APPEND _hdrs "${_gen}/${_stem}.dil.h")
        list(APPEND _stamps "${_gen}/${_stem}.dil.stamp")
    endforeach()
    # One control includes another's header: none compiles before all are written.
    # (The headers, not the stamps: dilc rewrites a header only when its text changed.)
    set_source_files_properties(${_srcs} PROPERTIES OBJECT_DEPENDS "${_hdrs}")
    add_library(${_lib} STATIC ${_srcs} ${_stamps})
    target_include_directories(${_lib} PRIVATE "${_gen}" ${DIL_SS_IFACE_INCLUDES})
    if(DIL_SS_IFACE_DEFINITIONS)
        target_compile_definitions(${_lib} PRIVATE ${DIL_SS_IFACE_DEFINITIONS})
    endif()
    if(DIL_SS_IFACE_OPTIONS)
        target_compile_options(${_lib} PRIVATE ${DIL_SS_IFACE_OPTIONS})
    endif()
    if(DIL_SS_IFACE_FEATURES)
        target_compile_features(${_lib} PRIVATE ${DIL_SS_IFACE_FEATURES})
    endif()
else()
    set(_lib dil_support)
    add_library(${_lib} STATIC ${DIL_SS_SOURCES})
    # What the targets it links in the project gave its sources (dil_opus's include dir, ...).
    if(DIL_SS_IFACE_INCLUDES)
        target_include_directories(${_lib} PRIVATE ${DIL_SS_IFACE_INCLUDES})
    endif()
    if(DIL_SS_IFACE_DEFINITIONS)
        target_compile_definitions(${_lib} PRIVATE ${DIL_SS_IFACE_DEFINITIONS})
    endif()
    if(DIL_SS_IFACE_OPTIONS)
        target_compile_options(${_lib} PRIVATE ${DIL_SS_IFACE_OPTIONS})
    endif()
    if(DIL_SS_IFACE_FEATURES)
        target_compile_features(${_lib} PRIVATE ${DIL_SS_IFACE_FEATURES})
    endif()
endif()

# The target's own properties: appended to, for the controls, what came from
# what it links (above).
foreach(_p COMPILE_DEFINITIONS COMPILE_OPTIONS INCLUDE_DIRECTORIES COMPILE_FEATURES MSVC_RUNTIME_LIBRARY
           CXX_STANDARD CXX_EXTENSIONS POSITION_INDEPENDENT_CODE INTERPROCEDURAL_OPTIMIZATION)
    if(NOT "${DIL_SS_${_p}}" STREQUAL "")
        if(_p MATCHES "^(COMPILE_DEFINITIONS|COMPILE_OPTIONS|INCLUDE_DIRECTORIES|COMPILE_FEATURES)$")
            set_property(TARGET ${_lib} APPEND PROPERTY ${_p} ${DIL_SS_${_p}})
        else()
            set_property(TARGET ${_lib} PROPERTY ${_p} ${DIL_SS_${_p}})   # one value: CXX_STANDARD, ...
        endif()
    endif()
endforeach()
# Where the projects look for it: <key>/lib/<config>/.
set_target_properties(${_lib} PROPERTIES ARCHIVE_OUTPUT_DIRECTORY "${_key_dir}/lib/$<CONFIG>")
