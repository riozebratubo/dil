# DIL for a device with a panel and no window system: dil_embedded_app().
#
# What dil_app() is for a phone or a desktop, for a board (dil/embedded/dil_embedded.h): the app's
# C++ and its .dil files, the shared host (dil/app/dil_app_embedded.cpp), one board, and the app's
# fonts carried in the program -- there are no system fonts to find. The software renderer draws
# everything, so the build must be configured with -DDIL_SOFT=ON.
#
#   dil_embedded_app(thermostat
#       SOURCES main.cpp
#       DIL     ${CMAKE_CURRENT_SOURCE_DIR}/thermostat.dil
#       BOARD   sim)                 # sim (a desktop window), linuxfb, pico, or NONE
#
#   BOARD     which of DIL's boards the program is built for. NONE adds no board: the project
#             adds its own source, with its entry point calling dil::embedded::run().
#             -DDIL_BOARD=<name> on the command line overrides it, so one project builds for the
#             simulator and for the device.
#   NAMESPACE, STYLE, ASSETS, ICONS      as dil_app()'s.
#   FONTS     the faces the text is drawn with, as <file.ttf>=<weight>; without it, DIL's own
#             Roboto Flex Regular (400), Medium (500) and Bold (700). The first of weight 400 is
#             the default face.
#   GLYPHS <file>  the app's glyphs made ahead of time: what a run of the app in the simulator
#             wrote with --bake-glyphs, with this build's FONTS, FONT_SUBSET and FONT_PAGE. The
#             device then draws them from the program's own bytes: the atlas page costs no memory
#             and its glyphs no time. A glyph that run never drew is still made on the device.
#   BAKE_IMAGES  every PNG and JPEG a .dil names by a literal source is decoded when the app is
#             built and carried as pixels, which the software renderer draws from where they lie:
#             no copy of a picture in memory, and no decoder in the program. Four bytes a pixel of
#             flash. A picture named any other way -- a source worked out while running -- is then
#             not shown.
#   FONT_BAKED  with GLYPHS: no font files in the program, and no TrueType code. Text is laid out
#             from the tables the baked file carries; a size the baking run never drew is drawn
#             from the nearest it did, scaled. What a microcontroller wants.
#   FONT_SUBSET  cut each face to the characters the app's .dil files write, and printable ASCII:
#             a third of a small firmware is its fonts otherwise. Not for an app that shows
#             text it did not write -- names from a server, another language's strings read at
#             run time -- whose characters would then be missing.
#   APP_ID    the app's identity (where its settings are kept on a board with a file system).
#   FONT_PAGE how many pixels a side a page of the glyph atlas is: 256 (64 KB a page) unless said.
#             A screen with a lot of large text draws faster with 512.
#   LIBS, INCLUDES, DEFINES              the target's own.
#
# -DDIL_BOARD_DEFINES=<name>=<value>;... on the command line are definitions for the board's own
# file: a Pico's pins and its panel's size (dil_board_pico.cpp).
if(COMMAND dil_embedded_app)
    return()
endif()

# The faces, as arrays in a source file of the build's own, and the calls that hand them to the
# host before it starts.
#
# <subset>: a list of the app's .dil files, or empty. With one, each face is first cut by dilc
# to the characters those files write and printable ASCII (dilc --subset-font, as dil_app()'s
# FONTS ... GLYPHS), which needs the dilc of the build to exist while it is configured
# (-DDIL_PREBUILT_DILC=ON); without it the faces go in whole, and the configure says so.
function(_dil_embedded_fonts target subset glyphs)
    set(_out "${CMAKE_BINARY_DIR}/gen/dil_embedded_fonts.cpp")
    set(_cut_dir "${CMAKE_BINARY_DIR}/gen/embedded-fonts")
    set(_can_cut FALSE)
    if(subset)
        if(DILC_EXE AND EXISTS "${DILC_EXE}")
            set(_can_cut TRUE)
            file(MAKE_DIRECTORY "${_cut_dir}")
            string(REPLACE ";" "\n" _sources_text "${subset}")
            file(WRITE "${_cut_dir}/sources.txt" "${_sources_text}\n")
        else()
            message(STATUS "dil_embedded_app(${target}): FONT_SUBSET needs dilc at configure time "
                           "(-DDIL_PREBUILT_DILC=ON); the fonts go in whole")
        endif()
    endif()
    set(_stale FALSE)
    if(NOT EXISTS "${_out}")
        set(_stale TRUE)
    endif()
    set(_files "")
    set(_weights "")
    foreach(_spec ${ARGN})
        string(REGEX MATCH "^(.*)=([0-9]+)$" _m "${_spec}")
        if(NOT _m)
            message(FATAL_ERROR "dil_embedded_app(): FONTS takes <file.ttf>=<weight>, not '${_spec}'")
        endif()
        get_filename_component(_file "${CMAKE_MATCH_1}" ABSOLUTE)
        set(_weight "${CMAKE_MATCH_2}")
        if(NOT EXISTS "${_file}")
            message(FATAL_ERROR "dil_embedded_app(): no font at ${_file}")
        endif()
        if(_can_cut)
            get_filename_component(_leaf "${_file}" NAME)
            execute_process(COMMAND "${DILC_EXE}" --subset-font "${_file}" "${_cut_dir}/${_leaf}" "${_cut_dir}/sources.txt"
                            RESULT_VARIABLE _cut_rc OUTPUT_QUIET ERROR_VARIABLE _cut_err)
            if(_cut_rc EQUAL 0 AND EXISTS "${_cut_dir}/${_leaf}")
                file(SIZE "${_file}" _was)
                file(SIZE "${_cut_dir}/${_leaf}" _now)
                message(STATUS "dil_embedded_app(${target}): ${_leaf} cut from ${_was} to ${_now} bytes")
                set(_file "${_cut_dir}/${_leaf}")
                set(_stale TRUE)
            else()
                message(WARNING "dil_embedded_app(${target}): ${_leaf} could not be cut (${_cut_err}); it goes in whole")
            endif()
        endif()
        list(APPEND _files "${_file}")
        list(APPEND _weights "${_weight}")
        if("${_file}" IS_NEWER_THAN "${_out}")
            set(_stale TRUE)
        endif()
    endforeach()
    # Another list of faces than the file was written from.
    set(_key "${_files};${_weights};${glyphs}")
    if(glyphs AND "${glyphs}" IS_NEWER_THAN "${_out}")
        set(_stale TRUE)
    endif()
    if(NOT "${_key}" STREQUAL "${DIL_EMBEDDED_FONTS_KEY}")
        set(_stale TRUE)
        set(DIL_EMBEDDED_FONTS_KEY "${_key}" CACHE INTERNAL "")
    endif()
    if(_stale)
        set(_cpp "// Generated by dil/cmake/dil_embedded.cmake. Do not edit.\n"
                 "#include \"dil/embedded/dil_embedded.h\"\n\nnamespace {\n")
        string(REPLACE ";" "" _cpp "${_cpp}")
        set(_regs "")
        set(_i 0)
        foreach(_file ${_files})
            list(GET _weights ${_i} _w)
            get_filename_component(_name "${_file}" NAME_WE)
            file(READ "${_file}" _hex HEX)
            string(LENGTH "${_hex}" _len)
            math(EXPR _bytes "${_len} / 2")
            # 32 bytes a line, so no compiler meets one line of hundreds of kilobytes.
            string(REGEX REPLACE "(................................................................)" "\\1\n" _hex "${_hex}")
            string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _hex "${_hex}")
            string(APPEND _cpp "const unsigned char kFont${_i}[] = {\n${_hex}\n};\n")
            string(APPEND _regs "    dil::embedded::add_font(\"${_name}\", ${_w}, kFont${_i}, ${_bytes});\n")
            math(EXPR _i "${_i} + 1")
        endforeach()
        if(glyphs)
            # The app's glyphs made ahead of time (font::adopt_baked()). Words, so that the page is
            # aligned for whatever reads it in place.
            file(READ "${glyphs}" _hex HEX)
            string(LENGTH "${_hex}" _len)
            math(EXPR _bytes "${_len} / 2")
            string(REGEX REPLACE "(................................................................)" "\\1\n" _hex "${_hex}")
            string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _hex "${_hex}")
            string(APPEND _cpp "alignas(4) const unsigned char kGlyphs[] = {\n${_hex}\n};\n")
            string(APPEND _regs "    dil::embedded::add_glyphs(kGlyphs, ${_bytes});\n")
        endif()
        string(APPEND _cpp "}\n\n// Called by the board's entry point's host before the app starts.\n"
                           "void dil_embedded_register_fonts()\n{\n${_regs}}\n")
        # Written only when it says something else: a configure that changes nothing compiles nothing.
        file(WRITE "${_out}.tmp" "${_cpp}")
        configure_file("${_out}.tmp" "${_out}" COPYONLY)
    endif()
    target_sources(${target} PRIVATE "${_out}")
endfunction()

function(dil_embedded_app name)
    cmake_parse_arguments(E "FONT_SUBSET;FONT_BAKED;BAKE_IMAGES" "NAMESPACE;STYLE;BOARD;APP_ID;FONT_PAGE;GLYPHS"
        "SOURCES;DIL;ASSETS;ICONS;FONTS;LIBS;INCLUDES;DEFINES" ${ARGN})
    if(NOT DIL_SOFT)
        message(FATAL_ERROR "dil_embedded_app(${name}): an embedded app is drawn by the software renderer; "
                            "configure with -DDIL_SOFT=ON")
    endif()
    if(NOT E_DIL)
        message(FATAL_ERROR "dil_embedded_app(${name}): DIL <file.dil>... is required, and the first one is the app's screen")
    endif()
    if(NOT E_NAMESPACE)
        set(E_NAMESPACE "ui")
    endif()
    if(DIL_BOARD)
        set(E_BOARD "${DIL_BOARD}")
    endif()
    if(NOT E_BOARD)
        set(E_BOARD "sim")
    endif()
    if(NOT E_FONTS)
        set(_ff "${DIL_ROOT}/fonts/roboto-flex")
        set(E_FONTS "${_ff}/RobotoFlex-Regular.ttf=400" "${_ff}/RobotoFlex-Medium.ttf=500" "${_ff}/RobotoFlex-Bold.ttf=700")
    endif()

    # A microcontroller with no operating system: one thread (dil_no_threads.h, read before
    # anything else by every file of the build), nowhere to keep settings, and the runtime cut
    # to what such a device has a use for (DIL_BARE_METAL, in _dil_define_support()).
    if(E_BOARD STREQUAL "pico")
        set(DIL_BARE_METAL TRUE)
        add_compile_definitions(DIL_NO_THREADS=1 DIL_BARE_METAL=1 DIL_EMBEDDED_NO_SETTINGS=1)
        add_compile_options(-include "${DIL_ROOT}/embedded/dil_no_threads.h")
    endif()

    # A device's program carries only what it reaches: every function and constant in a
    # section of its own, and the linker drops the ones nothing refers to. (The simulator is
    # a desktop program, built as any other.)
    if(NOT E_BOARD STREQUAL "sim" AND NOT MSVC)
        add_compile_options(-ffunction-sections -fdata-sections)
        add_link_options(-Wl,--gc-sections)
    endif()

    add_executable(${name} ${E_SOURCES} "${DIL_ROOT}/app/dil_app_embedded.cpp")
    target_compile_features(${name} PRIVATE cxx_std_17)
    target_compile_definitions(${name} PRIVATE DIL_UI_NS=${E_NAMESPACE} ${E_DEFINES})
    if(E_APP_ID)
        target_compile_definitions(${name} PRIVATE DIL_EMBEDDED_APP_ID="${E_APP_ID}")
    endif()
    if(E_INCLUDES)
        target_include_directories(${name} PRIVATE ${E_INCLUDES})
    endif()

    # The glyph atlas's pages (dil_font.cpp): 256 pixels a side, 64 KB each, where a phone's are 1024.
    # Before dil_add_ui(), which makes the dil_support that dil_font.cpp is compiled into.
    if(NOT E_FONT_PAGE)
        set(E_FONT_PAGE 256)
    endif()
    add_compile_definitions(DIL_FONT_PAGE_SIZE=${E_FONT_PAGE})
    # No font files in the program and nothing that reads them (dil/render/dil_font_baked.h).
    if(E_FONT_BAKED)
        if(NOT E_GLYPHS OR NOT EXISTS "${E_GLYPHS}")
            message(FATAL_ERROR "dil_embedded_app(${name}): FONT_BAKED carries no font files, so it needs GLYPHS: "
                                "the file a run of the app in the simulator writes with --bake-glyphs "
                                "(built without FONT_BAKED, which is what has fonts to bake)")
        endif()
        add_compile_definitions(DIL_FONT_BAKED=1)
    endif()

    # Pictures as pixels in the program, and no decoder (dilc --bake-images; dil_image.cpp).
    if(E_BAKE_IMAGES)
        set(DIL_BAKE_IMAGES TRUE)
        add_compile_definitions(DIL_NO_IMAGE_DECODERS=1)
    endif()

    set(_ui_args "")
    if(E_STYLE)
        list(APPEND _ui_args STYLE "${E_STYLE}")
    endif()
    if(E_ASSETS)
        list(APPEND _ui_args ASSETS ${E_ASSETS})
    endif()
    if(E_ICONS)
        list(APPEND _ui_args ICONS ${E_ICONS})
    endif()
    dil_add_ui(${name} ${E_DIL} NAMESPACE "${E_NAMESPACE}" ${_ui_args})

    set(_subset "")
    if(E_FONT_SUBSET)
        set(_subset "${E_DIL}")
    endif()
    set(_glyphs "")
    if(E_GLYPHS)
        get_filename_component(_glyphs "${E_GLYPHS}" ABSOLUTE)
        if(NOT EXISTS "${_glyphs}")
            message(STATUS "dil_embedded_app(${name}): no baked glyphs at ${_glyphs} yet "
                           "(the simulator's --bake-glyphs writes them); they are made on the device")
            set(_glyphs "")
        endif()
    endif()
    if(E_FONT_BAKED)
        _dil_embedded_fonts(${name} "" "${_glyphs}")
    else()
        _dil_embedded_fonts(${name} "${_subset}" "${_glyphs}" ${E_FONTS})
    endif()

    if(E_BOARD STREQUAL "sim")
        if(NOT WIN32)
            message(FATAL_ERROR "dil_embedded_app(${name}): the simulator board is a Windows program; "
                                "on Linux, BOARD linuxfb draws into a framebuffer, a virtual one included")
        endif()
        target_sources(${name} PRIVATE "${DIL_ROOT}/embedded/dil_board_sim.cpp")
        target_link_libraries(${name} PRIVATE user32 gdi32)
    elseif(E_BOARD STREQUAL "linuxfb")
        target_sources(${name} PRIVATE "${DIL_ROOT}/embedded/dil_board_linuxfb.cpp")
    elseif(E_BOARD STREQUAL "pico")
        if(NOT COMMAND pico_add_extra_outputs)
            message(FATAL_ERROR "dil_embedded_app(${name}): BOARD pico needs the Pico SDK brought in before project() "
                                "(pico_sdk_import.cmake, then pico_sdk_init()); see samples/thermostat/CMakeLists.txt")
        endif()
        target_sources(${name} PRIVATE "${DIL_ROOT}/embedded/dil_board_pico.cpp")
        target_link_libraries(${name} PRIVATE pico_stdlib hardware_spi hardware_i2c)
        pico_add_extra_outputs(${name})
    elseif(NOT E_BOARD STREQUAL "NONE")
        message(FATAL_ERROR "dil_embedded_app(${name}): BOARD is sim, linuxfb, pico or NONE, not '${E_BOARD}'")
    endif()

    # What a board file reads from the command line (-DDIL_BOARD_DEFINES=DIL_PICO_PIN_CS=5;...):
    # its wiring, its panel's size.
    if(DIL_BOARD_DEFINES)
        target_compile_definitions(${name} PRIVATE ${DIL_BOARD_DEFINES})
    endif()

    if(E_LIBS)
        target_link_libraries(${name} PRIVATE ${E_LIBS})
    endif()
    message(STATUS "DIL embedded app ${name}: board ${E_BOARD}")
endfunction()
