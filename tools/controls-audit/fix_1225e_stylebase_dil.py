"""Controls review 2026-12-25e: dilc's language server and the build read a style's
base (controls/<style>/base.txt) as the loader does. Run once."""
from edit_lib import sub, report
sub("dil/compiler/dil_lsp.cpp", '#include "dil_lexer.h"\n', '#include "dil_lexer.h"\n#include "dil_loader.h"\n')
sub("dil/compiler/dil_lsp.cpp", """        for (const std::string& sub : { style, std::string("common") })
        {""", """        // (the style, the styles it stands on -- base.txt -- then common/)
        std::vector<std::string> subs = dilc::ld::style_dirs(opt_.controls_dir, style);
        subs.push_back("common");
        for (const std::string& sub : subs)
        {""")
sub("dil/compiler/dil_lsp.cpp", """        for (const char* sub : { style.c_str(), "common" })
        {""", """        std::vector<std::string> subs = dilc::ld::style_dirs(opt_.controls_dir, style);
        subs.push_back("common");
        for (const std::string& sub : subs)
        {""")
sub("dil/CMakeLists.txt", """function(_dil_controls out_var style)
    set(_use "")
    file(GLOB _styled "${DIL_ROOT}/controls/${style}/*.dil")
    file(GLOB _common "${DIL_ROOT}/controls/common/*.dil")
    set(_controls ${_styled})
    foreach(_ctl IN LISTS _common)
        get_filename_component(_n "${_ctl}" NAME)
        if(NOT EXISTS "${DIL_ROOT}/controls/${style}/${_n}")
            list(APPEND _controls "${_ctl}")
        endif()
    endforeach()
""", """# A style may stand on another: controls/<style>/base.txt names the style whose
# files it uses wherever it has none of its own (materialp on material2, with a
# Theme and a switch of its own), as dilc's loader reads it (style_dirs()).
function(_dil_style_dirs out_var style)
    set(_dirs "${style}")
    set(_at "${style}")
    foreach(_step RANGE 7)
        if(NOT EXISTS "${DIL_ROOT}/controls/${_at}/base.txt")
            break()
        endif()
        file(STRINGS "${DIL_ROOT}/controls/${_at}/base.txt" _base LIMIT_COUNT 1)
        string(STRIP "${_base}" _base)
        if(_base STREQUAL "" OR _base IN_LIST _dirs)
            break()
        endif()
        list(APPEND _dirs "${_base}")
        set(_at "${_base}")
    endforeach()
    set(${out_var} "${_dirs}" PARENT_SCOPE)
endfunction()

function(_dil_controls out_var style)
    set(_use "")
    # The style's own files, then each style it stands on, then common/: a
    # file nearer the style wins over one of the same name further off.
    _dil_style_dirs(_dirs "${style}")
    list(APPEND _dirs common)
    set(_controls "")
    set(_have "")
    foreach(_dir IN LISTS _dirs)
        file(GLOB _there "${DIL_ROOT}/controls/${_dir}/*.dil")
        foreach(_ctl IN LISTS _there)
            get_filename_component(_n "${_ctl}" NAME)
            if(NOT _n IN_LIST _have)
                list(APPEND _have "${_n}")
                list(APPEND _controls "${_ctl}")
            endif()
        endforeach()
    endforeach()
""")
report()
