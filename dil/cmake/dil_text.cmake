# Opt-in text features: none is linked unless an app asks.
#
#     dil_app(... LOCALES de fr ar-EG hi
#                 TEXT bidi shaping emoji
#                 HYPHENATION en de)
#
# LOCALES      the CLDR number/date tables of the listed locales (dil/runtime/locale/)
# TEXT         bidi: UAX #9 reordering, caret and hit-testing in both directions
#              shaping: HarfBuzz (implies bidi)
#              emoji: colour glyphs, CBDT bitmaps and COLR layers (implies shaping)
# HYPHENATION  Liang's patterns for the listed languages (dil/render/hyph/)
#
# dil_app() strips these from its arguments and sets DIL_TEXT_LOCALES,
# DIL_TEXT_FEATURES and DIL_TEXT_HYPHENATION, which _dil_define_support() and the
# preview's nested project read through dil_text_sources().

# Splits the three keywords out of the arguments: <rest> gets everything else.
# A keyword's values run up to the next ALL_CAPS word, which no locale tag, TEXT
# feature or language code is.
function(dil_text_split_args rest)
    set(_rest "")
    set(_mode "")
    set(_loc "")
    set(_feat "")
    set(_hyph "")
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "LOCALES" OR _a STREQUAL "TEXT" OR _a STREQUAL "HYPHENATION")
            set(_mode "${_a}")
        elseif(_a MATCHES "^[A-Z][A-Z_0-9]+$")
            set(_mode "")
            list(APPEND _rest "${_a}")
        elseif(_mode STREQUAL "LOCALES")
            list(APPEND _loc "${_a}")
        elseif(_mode STREQUAL "TEXT")
            list(APPEND _feat "${_a}")
        elseif(_mode STREQUAL "HYPHENATION")
            list(APPEND _hyph "${_a}")
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()

    # shaping needs the bidi itemiser, emoji needs the shaper.
    if("emoji" IN_LIST _feat AND NOT "shaping" IN_LIST _feat)
        list(APPEND _feat shaping)
    endif()
    if("shaping" IN_LIST _feat AND NOT "bidi" IN_LIST _feat)
        list(APPEND _feat bidi)
    endif()
    foreach(_f IN LISTS _feat)
        if(NOT _f MATCHES "^(bidi|shaping|emoji)$")
            message(FATAL_ERROR "dil_app(): TEXT knows bidi, shaping and emoji, not '${_f}'")
        endif()
    endforeach()

    set(DIL_TEXT_LOCALES      "${_loc}"  PARENT_SCOPE)
    set(DIL_TEXT_FEATURES     "${_feat}" PARENT_SCOPE)
    set(DIL_TEXT_HYPHENATION  "${_hyph}" PARENT_SCOPE)
    set(${rest}               "${_rest}" PARENT_SCOPE)
endfunction()

# What DIL_TEXT_* ask for, `root` being the dil/ directory:
#   locale_srcs   generated locale tables: they register themselves before main(),
#                 so they go into the app itself, not into a static library
#   support_srcs  the engine, for dil_support / dil_runtime
#   defs          its compile definitions
#   incs          include directories (HarfBuzz's public headers)
function(dil_text_sources root locale_var support_var defs_var inc_var)
    set(_loc "")
    set(_sup "")
    set(_defs "")
    set(_inc "")

    foreach(_tag IN LISTS DIL_TEXT_LOCALES)
        string(REGEX REPLACE "[^A-Za-z0-9]" "_" _id "${_tag}")
        set(_file "${root}/runtime/locale/dil_loc_${_id}.cpp")
        if(NOT EXISTS "${_file}")
            message(FATAL_ERROR
                "LOCALES: no table for '${_tag}' -- dil/runtime/locale/ has the ones "
                "tests/text-layout/gen_locale.py made (locales.txt lists them)")
        endif()
        list(APPEND _loc "${_file}")
        # The language's collation tailoring, when CLDR has one
        # (tests/text-layout/gen_collate.py; collations.txt lists them): "de-CH"
        # sorts as "de". Once per language.
        string(REGEX REPLACE "[-_].*$" "" _lang "${_tag}")
        set(_coll "${root}/runtime/locale/dil_coll_${_lang}.cpp")
        if(EXISTS "${_coll}" AND NOT "${_coll}" IN_LIST _loc)
            list(APPEND _loc "${_coll}")
        endif()
    endforeach()

    if(DIL_TEXT_HYPHENATION)
        list(APPEND _defs DIL_TEXT_HYPHEN=1)
        list(APPEND _sup "${root}/render/dil_hyphen.cpp")
        foreach(_lang IN LISTS DIL_TEXT_HYPHENATION)
            string(REGEX REPLACE "[^A-Za-z0-9]" "_" _id "${_lang}")
            set(_file "${root}/render/hyph/dil_hy_${_id}.cpp")
            if(NOT EXISTS "${_file}")
                message(FATAL_ERROR
                    "HYPHENATION: no patterns for '${_lang}' -- dil/render/hyph/ has the ones "
                    "tests/text-layout/gen_hyph.py made (languages.txt lists them)")
            endif()
            list(APPEND _loc "${_file}")
        endforeach()
    endif()

    if("bidi" IN_LIST DIL_TEXT_FEATURES)
        list(APPEND _defs DIL_TEXT_BIDI=1)
        list(APPEND _sup "${root}/render/dil_bidi.cpp" "${root}/render/dil_textcx.cpp")
    endif()
    if("shaping" IN_LIST DIL_TEXT_FEATURES)
        list(APPEND _defs DIL_TEXT_SHAPING=1)
        list(APPEND _sup "${root}/third_party/harfbuzz/dil_harfbuzz.cc")
        list(APPEND _inc "${root}/third_party/harfbuzz")
    endif()
    if("emoji" IN_LIST DIL_TEXT_FEATURES)
        list(APPEND _defs DIL_TEXT_EMOJI=1)
        list(APPEND _sup "${root}/render/dil_textcolor.cpp")
    endif()

    set(${locale_var}  "${_loc}"  PARENT_SCOPE)
    set(${support_var} "${_sup}"  PARENT_SCOPE)
    set(${defs_var}    "${_defs}" PARENT_SCOPE)
    set(${inc_var}     "${_inc}"  PARENT_SCOPE)
endfunction()
