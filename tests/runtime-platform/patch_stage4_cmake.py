# v11 stage 4: the app's CMakeLists.txt without the old gallery toolkit, and
# the project renamed to dil_minimal.

def patch(path, pairs):
    s = open(path, encoding='utf-8').read()
    for a, b in pairs:
        assert s.count(a) == 1, (path, a[:60])
        s = s.replace(a, b, 1)
    open(path, 'w', encoding='utf-8').write(s)

s = open('CMakeLists.txt', encoding='utf-8').read()
start = s.index('project(imgui_minimal CXX C)')
end = s.index('# ---------------------------------------------------------------------------\n# Size-first codegen.')
s = s[:start] + '''project(dil_minimal CXX C)

# The DIL runtime and everything dilc generates are C++17.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# Sources
# ---------------------------------------------------------------------------
# The host (src/main.cpp), the demo's address book, and the NDK's glue. The UI
# itself is ui/*.dil, compiled by dil_add_ui() below.
set(GLUE_DIR ${ANDROID_NDK}/sources/android/native_app_glue)

add_library(main SHARED
    src/main.cpp
    src/contacts.cpp
    ${GLUE_DIR}/android_native_app_glue.c)

target_include_directories(main PRIVATE
    ${GLUE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/src)

''' + s[end:]

patch_pairs = [
    ("#   -fno-exceptions/-rtti    our code neither throws nor needs typeinfo, so no\n"
     "#                            unwind tables are emitted for any of it -- and\n"
     "#                            that includes all ~230 KB of ImGui, which is where\n"
     "#                            enabling exceptions would actually hurt. libc++ is\n"
     "#                            prebuilt with exceptions and brings its own; see\n"
     "#                            dil/README.md for what that came to.\n",
     "#   -fno-exceptions/-rtti    our code neither throws nor needs typeinfo, so no\n"
     "#                            unwind tables are emitted for any of it. libc++ is\n"
     "#                            prebuilt with exceptions and brings its own; see\n"
     "#                            dil/README.md for what that came to.\n"),
    ("# Deliberately placed AFTER the compile definitions and flags above: dil_support\n"
     "# inherits them from `main`, so the DIL runtime sees the same trimmed ImGui and\n"
     "# is built to the same size settings. Move this earlier and it silently gets\n"
     "# neither.\n",
     "# Deliberately placed AFTER the compile flags above: dil_support inherits them\n"
     "# from `main`, so the DIL runtime is built to the same size settings. Move this\n"
     "# earlier and it silently does not get them.\n"),
]
for a, b in patch_pairs:
    assert s.count(a) == 1, a[:60]
    s = s.replace(a, b, 1)
open('CMakeLists.txt', 'w', encoding='utf-8').write(s)
print('ok')
