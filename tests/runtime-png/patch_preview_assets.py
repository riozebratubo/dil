# The preview looks for an Image's run-time sources beside the .dil files it
# was given, which is where the APK's assets come from on the device.
import io

p = 'dil/preview/dil_preview.cpp'
s = io.open(p, encoding='utf-8').read()

old = """#ifndef DIL_PREVIEW_WATCH
#define DIL_PREVIEW_WATCH ""
"""
assert old in s, 'define anchor'
s = s.replace(old, """#ifndef DIL_PREVIEW_ASSETS
#define DIL_PREVIEW_ASSETS ""
#endif

#ifndef DIL_PREVIEW_WATCH
#define DIL_PREVIEW_WATCH ""
""", 1)

old = """    // The files whose saving rebuilds the screen, as dil_add_preview() listed
    // them. '|' rather than ';' because that is what survived the way here."""
assert old in s, 'watch anchor'

new = """    // Where an Image looks for a source it was handed at run time: the
    // directory of each .dil, which is what a source is relative to and where
    // the build packs the APK's assets from.
    {
        const std::string list = DIL_PREVIEW_ASSETS;
        size_t at = 0;
        while (at <= list.size() && !list.empty())
        {
            const size_t bar = list.find('|', at);
            const std::string one = list.substr(at, bar == std::string::npos ? std::string::npos : bar - at);
            if (!one.empty())
                dil::desktop::add_asset_root(one);
            if (bar == std::string::npos)
                break;
            at = bar + 1;
        }
    }

    // The files whose saving rebuilds the screen, as dil_add_preview() listed
    // them. '|' rather than ';' because that is what survived the way here."""
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('preview ok')

# ---- the CMake that hands the roots over -----------------------------------
p = 'dil/preview/CMakeLists.txt'
s = io.open(p, encoding='utf-8').read()
old = """string(REPLACE ";" "|" _watch_arg "${DIL_WATCH_FILES}")"""
assert old in s, 'cmake watch anchor'
new = """string(REPLACE ";" "|" _watch_arg "${DIL_WATCH_FILES}")

# The directory of each .dil, which is what an Image's source is relative to.
set(_asset_roots "")
foreach(_dil IN LISTS DIL_UI_FILES)
    get_filename_component(_d "${_dil}" DIRECTORY)
    if(NOT _d IN_LIST _asset_roots)
        list(APPEND _asset_roots "${_d}")
    endif()
endforeach()
string(REPLACE ";" "|" _assets_arg "${_asset_roots}")"""
s = s.replace(old, new, 1)

old = """    DIL_PREVIEW_WATCH="${_watch_arg}\""""
assert old in s, 'cmake define anchor'
s = s.replace(old, """    DIL_PREVIEW_WATCH="${_watch_arg}"
    DIL_PREVIEW_ASSETS="${_assets_arg}\"""", 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('cmake ok')
