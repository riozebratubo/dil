#
# qt2dil - converts a Qt6/CMake/QML app into a DIL project.
#
# A HOST tool, like dilc: it reads sources and writes sources, never builds or
# runs the Qt app. It links dilc_core (dil/compiler) so that the .dil it writes
# can be put through dilc's own loader, parser and sema before it is written
# out -- the must-compile gate.
#
# Added by dil/compiler/CMakeLists.txt when DILC_BUILD_QT2DIL is on:
#     dil/convert/dev/build-qt2dil.ps1
#
file(GLOB QT2DIL_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/qt2dil_*.cpp")
add_executable(qt2dil ${QT2DIL_SOURCES})

target_link_libraries(qt2dil PRIVATE dilc_core)

# The dilc built beside it: qt2dil runs it for `--compile-catalog` (the .po -> catalog C++ step of a translation).
add_dependencies(qt2dil dilc)
target_compile_definitions(qt2dil PRIVATE QT2DIL_DILC_EXE="$<TARGET_FILE:dilc>")

# qt2dil_compat.h is carried inside the executable (qt2dil_compat.cpp writes it into each converted
# project): turned into adjacent raw string literals of 6000 characters, which MSVC takes where it would
# refuse one literal of the whole file.
foreach(_hdr compat compat_sql)
    set(_hdr_file "${CMAKE_CURRENT_LIST_DIR}/qt2dil_${_hdr}.h")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_hdr_file}")
    file(READ "${_hdr_file}" _hdr_text)
    string(LENGTH "${_hdr_text}" _hdr_len)
    set(_hdr_inc "")
    set(_hdr_pos 0)
    while(_hdr_pos LESS _hdr_len)
        string(SUBSTRING "${_hdr_text}" ${_hdr_pos} 6000 _hdr_piece)
        string(APPEND _hdr_inc "R\"QT2DIL(${_hdr_piece})QT2DIL\"
")
        math(EXPR _hdr_pos "${_hdr_pos} + 6000")
    endwhile()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/qt2dil_${_hdr}_data.inc" "${_hdr_inc}")
endforeach()
target_include_directories(qt2dil PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

# Where the DIL tree is: the generated CMakeLists.txt includes
# <dil root>/CMakeLists.txt, and the gate reads the controls from <dil root>/controls.
get_filename_component(QT2DIL_DIL_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
target_compile_definitions(qt2dil PRIVATE QT2DIL_DIL_ROOT="${QT2DIL_DIL_ROOT}")

# A UTF-8 process code page, as dilc has it: paths with any characters in them.
if(MSVC)
    target_sources(qt2dil PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../compiler/dilc.manifest")
endif()

if(QT2DIL_OUTPUT_DIR)
    set_target_properties(qt2dil PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${QT2DIL_OUTPUT_DIR}$<0:>")
endif()
