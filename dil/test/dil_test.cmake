#
# DIL Test's build: dil_add_test(), and the libraries it links. See
# md and dil/test/dil_test.h.
#
# include() this from any CMake project -- a desktop one that only builds
# tests, or an app's, where dil/CMakeLists.txt includes it for you:
#
#     include(path/to/dil/test/dil_test.cmake)
#     dil_add_test(json_test
#         SOURCES json_test.cpp
#         LIBS    my_code)
#
# dil_add_test(<name>
#     SOURCES  <file>...     the tests (.cpp)
#     [LIBS    <target>...]  what they test, linked PRIVATE
#     [INCLUDES <dir>...]    extra include directories
#     [DEFINES  <def>...]    extra compile definitions
#     [LABELS   <label>...]  ctest labels beyond "dil"
#     [ARGS     <arg>...]    the command line ctest runs it with
#     [DIL <file.dil>...]    screens under test, driven headless through
#                            dil::test::Screen<T> -- see
#                            the function below for what this links instead
#     [DIL_NAMESPACE <ns>] [DIL_STYLE <style>]   dil_add_ui()'s, for DIL above
#     [ACCESSIBILITY]        the screens keep their Accessible.*, as an app with
#                            dil_app(... ACCESSIBILITY) does: what role: and name:
#                            selectors find (dil/cmake/dil_a11y.cmake)
#     [NO_MAIN])             the sources have their own main() (calling
#                            dil::test::run(), or RUN_ALL_TESTS())
#
# builds an executable linked with dil_test, dil_test_main and (SOURCES alone)
# dil_test_base, or (DIL given too) the real runtime, and registers it with
# ctest under the label "dil", so `ctest -L dil` runs every DIL suite. Under
# the Android toolchain the executable is built but not registered: it runs on
# the phone.
#
# The libraries, made once per project:
#
#   dil_test        the core: registration, checks, runner, outputs, the loop
#   dil_test_main   main() -> dil::test::run()
#   dil_test_base   what the core needs from DIL when the program does not
#                   link its runtime: dil::log, dil::after/post and the frame
#                   loop's host calls as no-ops (dil_test_host.cpp) -- not
#                   linked into a test that names DIL, which links the real
#                   thing (dil_support) through dil_add_ui() instead
#
# None of it is part of dil_support or reaches an app.
#

# enable_testing() is a directory's, and has no effect from inside a function.
if(NOT ANDROID)
    enable_testing()
endif()

get_filename_component(_DIL_TEST_DIR "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
get_filename_component(_DIL_TEST_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

# The options the libraries and the tests are compiled with. Tests are not
# built size-first: exceptions and RTTI stay on, since the code under test
# (and GoogleTest-style EXPECT_THROW) may want them.
function(_dil_test_options target)
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_include_directories(${target} PRIVATE "${_DIL_TEST_ROOT}")
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8 /EHsc /permissive- /W3 /MP)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
    endif()
endfunction()

function(_dil_test_libraries)
    if(TARGET dil_test)
        return()
    endif()
    add_library(dil_test STATIC
        "${_DIL_TEST_DIR}/dil_test.cpp"
        "${_DIL_TEST_DIR}/dil_test_loop.cpp")
    _dil_test_options(dil_test)

    # glibc before 2.34 keeps threads and dlopen() (the picture checks' EGL) in libpthread and libdl: name them,
    # so a test links on a Debian 11 sysroot as it does on a newer glibc where they are part of libc.
    if(UNIX AND NOT ANDROID AND NOT APPLE)
        find_package(Threads REQUIRED)
        target_link_libraries(dil_test PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
    endif()
    # The Mac's picture checks draw through a CGL context (dil_test_grab.cpp).
    if(APPLE AND DIL_PLATFORM STREQUAL "ios")
        # ... and on iOS through an EAGLContext made in dil_test_grab_ios.mm.
        target_sources(dil_test PRIVATE "${_DIL_TEST_DIR}/dil_test_grab_ios.mm")
        set_source_files_properties("${_DIL_TEST_DIR}/dil_test_grab_ios.mm" PROPERTIES LANGUAGE CXX
                                    COMPILE_FLAGS "-x objective-c++ -fobjc-arc")
        target_link_libraries(dil_test PUBLIC "-framework OpenGLES" "-framework Foundation" "-framework CoreFoundation")
    elseif(APPLE)
        target_link_libraries(dil_test PUBLIC "-framework OpenGL" "-framework CoreFoundation")
    endif()

    add_library(dil_test_main STATIC "${_DIL_TEST_DIR}/dil_test_main.cpp")
    _dil_test_options(dil_test_main)
    target_link_libraries(dil_test_main PUBLIC dil_test)

    add_library(dil_test_base STATIC
        "${_DIL_TEST_ROOT}/dil/runtime/dil_log.cpp"
        "${_DIL_TEST_ROOT}/dil/runtime/dil_after.cpp"
        "${_DIL_TEST_DIR}/dil_test_host.cpp")
    _dil_test_options(dil_test_base)
    if(ANDROID)
        target_link_libraries(dil_test_base PUBLIC log)
    endif()
endfunction()

# The face a screen under test draws with unless the suite sets its own
# (dil_test_screen.cpp): the repository's Roboto Flex, embedded in the program
# rather than read from a path, so a test measures and draws the same text on
# every machine, a phone's /data/local/tmp included. One object library per
# project, its source written at configure time from dil/fonts/roboto-flex;
# each face hands itself to dil_test_screen.cpp from a static initializer
# (register_bundled_font), so a program built without it -- the raw-cl.exe
# *-dtest scripts list their own sources -- still links, with no default face.
function(_dil_test_fonts)
    if(TARGET dil_test_fonts)
        return()
    endif()
    set(_dir "${_DIL_TEST_ROOT}/dil/fonts/roboto-flex")
    set(_out "${CMAKE_BINARY_DIR}/dil_test_fonts.cpp")
    set(_faces Regular Medium Bold)
    set(_weight_Regular 400)
    set(_weight_Medium 500)
    set(_weight_Bold 700)
    set(_stale FALSE)
    if(NOT EXISTS "${_out}")
        set(_stale TRUE)
    endif()
    foreach(_f ${_faces})
        if("${_dir}/RobotoFlex-${_f}.ttf" IS_NEWER_THAN "${_out}")
            set(_stale TRUE)
        endif()
    endforeach()
    if(_stale)
        set(_cpp "// Generated by dil/test/dil_test.cmake from dil/fonts/roboto-flex. Do not edit.\n")
        string(APPEND _cpp "#include <stddef.h>\n"
                           "namespace dil { namespace test { namespace detail {\n"
                           "void register_bundled_font(const char* name, int weight, const unsigned char* data, size_t size);\n"
                           "} } }\n"
                           "namespace {\n")
        set(_regs "")
        foreach(_f ${_faces})
            file(READ "${_dir}/RobotoFlex-${_f}.ttf" _hex HEX)
            string(LENGTH "${_hex}" _len)
            math(EXPR _bytes "${_len} / 2")
            # 32 bytes a line, so no compiler meets one 300 KB line.
            string(REGEX REPLACE "(................................................................)" "\\1\n" _hex "${_hex}")
            string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _hex "${_hex}")
            string(APPEND _cpp "const unsigned char k${_f}[] = {\n${_hex}\n};\n")
            string(APPEND _regs "        ::dil::test::detail::register_bundled_font(\"dil-test/RobotoFlex-${_f}\", "
                                "${_weight_${_f}}, k${_f}, ${_bytes});\n")
        endforeach()
        string(APPEND _cpp "struct Register\n{\n    Register()\n    {\n${_regs}    }\n} g_register;\n}\n")
        file(WRITE "${_out}" "${_cpp}")
    endif()
    # OBJECT, not STATIC: nothing names a symbol in it, so a static library's
    # member would never be pulled in and its initializer never run.
    add_library(dil_test_fonts OBJECT "${_out}")
    _dil_test_options(dil_test_fonts)
endfunction()

# DIL      <file.dil>...     screens under test, driven by dil::test::Screen<T>
# compiled with -DDIL_TEST_HOOKS
#                            (dilc's id table, property reads and signal
#                            listen(), the same tables the preview's inspector
#                            uses -- see dil_reflect.h and dil_emit.cpp) and
#                            linked against the real runtime (dil_support),
#                            not dil_test_base's no-op stand-ins: a UI test
#                            needs dil::input, layout and painting for real.
# [DIL_NAMESPACE <ns>]       the DIL screens' namespace; "ui" by default
# [DIL_STYLE <style>]        dil_add_ui()'s STYLE; "material" by default
# [ACCESSIBILITY]            dil_app()'s: Accessible.* kept, for role:/name:
# [IMAGE_WEBP] [IMAGE_AVIF] [IMAGE_HEIC]
#                            dil_app()'s picture formats (dil_image_formats.cmake)
# [ROUTES <file.nav>...]     dil_app()'s: the app's routes
# [LINKS <prefix>...]        dil_app()'s link prefixes, for Nav.open() and <route>Url()
function(dil_add_test name)
    cmake_parse_arguments(T "NO_MAIN;ACCESSIBILITY;IMAGE_WEBP;IMAGE_AVIF;IMAGE_HEIC" "DIL_NAMESPACE;DIL_STYLE"
        "SOURCES;LIBS;INCLUDES;DEFINES;LABELS;ARGS;DIL;ROUTES;LINKS" ${ARGN})
    # Before dil_add_ui() below, which makes dil_support with them.
    set(DIL_IMAGE_WEBP ${T_IMAGE_WEBP})
    set(DIL_IMAGE_AVIF ${T_IMAGE_AVIF})
    set(DIL_IMAGE_HEIC ${T_IMAGE_HEIC})
    # A suite written entirely as TestCase .test.dil has no
    # C++ of its own -- dilc's own registration glue is the only source --
    # so SOURCES is only required when DIL is not given either.
    if(NOT T_SOURCES AND NOT T_DIL)
        message(FATAL_ERROR "dil_add_test(${name}): no SOURCES and no DIL")
    endif()
    _dil_test_libraries()

    add_executable(${name} ${T_SOURCES})
    _dil_test_options(${name})
    if(T_INCLUDES)
        target_include_directories(${name} PRIVATE ${T_INCLUDES})
    endif()
    if(T_DEFINES)
        target_compile_definitions(${name} PRIVATE ${T_DEFINES})
    endif()

    if(T_DIL)
        if(NOT COMMAND dil_add_ui)
            message(FATAL_ERROR
                "dil_add_test(${name}): DIL needs dil/CMakeLists.txt included first "
                "(it builds dilc and defines dil_add_ui)")
        endif()
        if(NOT T_DIL_NAMESPACE)
            set(T_DIL_NAMESPACE "ui")
        endif()
        if(NOT T_DIL_STYLE)
            set(T_DIL_STYLE "material")
        endif()
        # Before dil_add_ui(): it makes (or reuses) this project's dil_support
        # from THIS target's own compile definitions -- see dil/CMakeLists.txt's
        # "inherit the consuming target's compile settings" -- so dil_support
        # and the screens it links agree on DIL_TEST_HOOKS and Component's
        # layout stays one shape across every translation unit that sees it.
        # A test project builds its own dil_support (an app's tests/ do, in
        # their own build directory), so this never collides with an app's.
        target_compile_definitions(${name} PRIVATE DIL_TEST_HOOKS)
        # ACCESSIBILITY: the screen keeps its Accessible.*, for role:/name:
        # selectors, as an app with dil_app(... ACCESSIBILITY) does.
        if(T_ACCESSIBILITY)
            set(DIL_ACCESSIBILITY TRUE)
            target_compile_definitions(${name} PRIVATE DIL_ACCESSIBILITY=1)
        endif()
        # -DDIL_TEST_D3D11=ON: both graphics backends in the test
        # program, so DIL_TEST_RENDERER=d3d11 draws its pictures with Direct3D 11.
        if(WIN32 AND DIL_TEST_D3D11)
            target_compile_definitions(${name} PRIVATE DIL_GPU_DISPATCH DIL_HAVE_D3D11)
            target_link_libraries(${name} PRIVATE d3d11 dxgi)
        endif()
        target_sources(${name} PRIVATE "${_DIL_TEST_ROOT}/dil/runtime/dil_reflect.cpp")
        set(_t_routes "")
        if(T_ROUTES)
            set(_t_routes ROUTES ${T_ROUTES})
        endif()
        set(DIL_LINKS ${T_LINKS})
        dil_add_ui(${name} ${T_DIL} NAMESPACE "${T_DIL_NAMESPACE}" STYLE "${T_DIL_STYLE}" ${_t_routes})
        target_sources(${name} PRIVATE
            "${_DIL_TEST_DIR}/dil_test_screen.cpp"
            "${_DIL_TEST_DIR}/dil_test_find.cpp"
            # dil::test::TestCaseBase: what a TestCase-rooted
            # .test.dil's generated class derives from. Harmless to link when
            # no .test.dil is among DIL's files -- nothing references it.
            "${_DIL_TEST_DIR}/dil_test_case.cpp"
            # Picture checks: grab()'s offscreen GL context and
            # Bitmap::matches(). dil_gl.cpp/dil_grab.cpp/dil_png*.cpp/
            # dil_deflate.cpp it calls into are already part of dil_support
            # (above, via dil_add_ui), so nothing else needs adding on the
            # desktop; Android needs EGL too (GLESv3 is dil_support's already).
            "${_DIL_TEST_DIR}/dil_test_grab.cpp")
        _dil_test_fonts()
        target_sources(${name} PRIVATE $<TARGET_OBJECTS:dil_test_fonts>)
        if(ANDROID)
            target_link_libraries(${name} PRIVATE EGL)
        endif()
    endif()

    # The code under test first, so what it defines wins over dil_test_base's
    # copies; dil_test after it, since the tests' checks call into it.
    target_link_libraries(${name} PRIVATE ${T_LIBS} dil_test)
    if(NOT T_NO_MAIN)
        target_link_libraries(${name} PRIVATE dil_test_main)
    endif()
    if(NOT T_DIL)
        # dil_support (from dil_add_ui, above) already supplies dil::log,
        # dil::after/post and the frame-task hooks for real; dil_test_base's
        # stand-ins define the same symbols and only belong in a program with
        # no runtime of its own.
        target_link_libraries(${name} PRIVATE dil_test_base)
    endif()

    if(NOT ANDROID)
        add_test(NAME ${name} COMMAND ${name} ${T_ARGS})
        # ctest's own default working directory is the build tree, not the
        # source one -- unlike running the exe by hand from where its
        # CMakeLists.txt sits. A picture check's golden path (dil_test_grab.h)
        # is relative and needs the two to agree, so this test's own source
        # directory is what ctest uses too.
        set_tests_properties(${name} PROPERTIES
            LABELS "dil;${T_LABELS}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endfunction()

# dil_android_test_apk(<name>
#     SOURCES  <file>...     the tests (.cpp)
#     [LIBS    <target>...]  what they test, linked PRIVATE
#     [DIL <file.dil>...]    screens under test, same meaning as dil_add_test's
#                             DIL, compiled with -DDIL_TEST_HOOKS
#     [DIL_NAMESPACE <ns>] [DIL_STYLE <style>]
#
# The other device path, for whatever the plain
# executable dil_add_test() also builds under ANDROID cannot run: anything
# that touches JNI (bt, the Android net backend, the IME bridge,
# FileProvider) or opens a GL surface (grab(), stage T4) -- a bare executable
# pushed to /data/local/tmp has no JavaVM and no ANativeActivity for those to
# attach to.
#
# Builds a shared library target literally named "main", exactly as
# dil_android_app() does: dil_test_android_main.cpp's android_main() in place
# of dil/app/dil_app.cpp, everything else (android_native_app_glue,
# dil_add_ui() for DIL, link flags) the same shape. That fixed name and the
# ordinary CMakeLists.txt/AndroidManifest.xml layout mean build.ps1 packages
# and installs this exactly like any DIL app --
#
#     .\build.ps1 -Project <this test's own directory> -Install
#
# -- nothing new for that script to learn. Unlike dil_android_app(), this
# function writes no AndroidManifest.xml: only the test itself knows which
# permissions it needs (INTERNET, BLUETOOTH_CONNECT, ...), so the test's own
# directory supplies one, the same way every sample under samples/ does.
# dil/test/android/AndroidManifest.example.xml is a copyable starting point.
# name(${name}) is the CMake target's *label* only, kept distinct from the
# fixed build target "main" for logging and dependency tracking; there is
# still exactly one Android APK target per CMakeLists.txt, as
# dil_android_app() already requires.
function(dil_android_test_apk name)
    cmake_parse_arguments(A "" "DIL_NAMESPACE;DIL_STYLE" "SOURCES;LIBS;DIL" ${ARGN})
    if(NOT ANDROID)
        message(FATAL_ERROR
            "dil_android_test_apk(${name}): this is an Android APK; configure with the "
            "NDK's android.toolchain.cmake (build.ps1 -Project ... does).")
    endif()
    if(NOT A_SOURCES AND NOT A_DIL)
        message(FATAL_ERROR "dil_android_test_apk(${name}): no SOURCES and no DIL")
    endif()
    _dil_test_libraries()

    set(_glue "${ANDROID_NDK}/sources/android/native_app_glue")
    add_library(main SHARED
        ${A_SOURCES}
        "${_DIL_TEST_DIR}/dil_test_android_main.cpp"
        "${_glue}/android_native_app_glue.c")
    add_custom_target(${name} DEPENDS main)
    _dil_test_options(main)
    target_include_directories(main PRIVATE "${_glue}" "${CMAKE_CURRENT_SOURCE_DIR}")
    set_source_files_properties("${_glue}/android_native_app_glue.c" PROPERTIES
        COMPILE_OPTIONS "-Wno-unused-parameter")

    if(A_DIL)
        if(NOT COMMAND dil_add_ui)
            message(FATAL_ERROR
                "dil_android_test_apk(${name}): DIL needs dil/CMakeLists.txt included first "
                "(it builds dilc and defines dil_add_ui)")
        endif()
        if(NOT A_DIL_NAMESPACE)
            set(A_DIL_NAMESPACE "ui")
        endif()
        if(NOT A_DIL_STYLE)
            set(A_DIL_STYLE "material")
        endif()
        # DIL_TEST_HAS_RUNTIME: dil_test_android_main.cpp's own guard for
        # calling dil::android::attach()/detach() (dil_support's, from
        # dil_add_ui() below) -- a no-DIL suite links no dil_support and
        # would fail to link on those two symbols, so it gets neither call.
        # A test that needs dil::android::activity() (bt, the Android net
        # backend, the IME, FileProvider) without a screen of its own is a
        # real, narrow gap this leaves -- give it a trivial DIL screen to
        # pull dil_support in, rather than teaching this function to link
        # dil::android::attach()'s own dependencies (dil_a11y, dil_settings,
        # ...) on their own, which is most of dil_support anyway.
        target_compile_definitions(main PRIVATE DIL_TEST_HOOKS DIL_TEST_HAS_RUNTIME)
        target_sources(main PRIVATE "${_DIL_TEST_ROOT}/dil/runtime/dil_reflect.cpp")
        dil_add_ui(main ${A_DIL} NAMESPACE "${A_DIL_NAMESPACE}" STYLE "${A_DIL_STYLE}")
        target_sources(main PRIVATE
            "${_DIL_TEST_DIR}/dil_test_screen.cpp"
            "${_DIL_TEST_DIR}/dil_test_find.cpp"
            "${_DIL_TEST_DIR}/dil_test_case.cpp"
            "${_DIL_TEST_DIR}/dil_test_grab.cpp")
        _dil_test_fonts()
        target_sources(main PRIVATE $<TARGET_OBJECTS:dil_test_fonts>)
    endif()

    # As dil_add_test(): the code under test first, dil_test after; dil_test_base
    # only when nothing above already supplied dil::log/dil::after for real.
    target_link_libraries(main PRIVATE ${A_LIBS} dil_test)
    if(NOT A_DIL)
        target_link_libraries(main PRIVATE dil_test_base)
    endif()

    # Nothing references android_main by name (native_app_glue calls it
    # through ANativeActivity_onCreate, which the manifest names by string),
    # so both need keeping as GC roots, as dil_android_app() also does.
    target_link_options(main PRIVATE -u ANativeActivity_onCreate)
    target_link_libraries(main PRIVATE android EGL GLESv3 log m)
endfunction()
