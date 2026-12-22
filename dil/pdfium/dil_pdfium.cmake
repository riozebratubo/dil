# PDFium's build, opt-in (an app's port).
#
# PDFium is a prebuilt shared library DIL never compiles -- ~3-4 MB of someone
# else's C++ per platform -- and an app that does not read PDFs should pay for
# none of it. So it is not part of dil_support: an app that wants it says so --
#
#     dil_android_app(SOURCES main.cpp DIL main.dil PDFIUM)
#
# -- and gets libpdfium.so fetched for the ABI being built, linked, and packed
# into lib/<abi>/ next to libmain.so (build.ps1, reading gen/dil_shared_libs.txt --
# see dil_android_app()'s SHARED_LIBS, which PDFIUM feeds into the same list).
# The desktop preview gets the same through the same keyword: pdfium.dll.lib
# linked into dil_runtime.dll, pdfium.dll copied beside dil-preview.exe.
#
# Where the binaries come from: DIL_PDFIUM_DIR, by default
# dil/third_party/pdfium/<platform>. If a platform's directory is not there
# already it is downloaded once, at configure time, and checked against the
# hash pinned in fetch_pdfium.cmake. A project that keeps its own copy sets
# DIL_PDFIUM_DIR to the directory that holds every platform's subdirectory
# (-DDIL_PDFIUM_DIR=... or set(... CACHE) before include()) and is never
# fetched for.
#
# Included from dil/CMakeLists.txt and from dil/preview/CMakeLists.txt.

include("${CMAKE_CURRENT_LIST_DIR}/fetch_pdfium.cmake")

get_filename_component(_dil_pdfium_default "${CMAKE_CURRENT_LIST_DIR}/../third_party/pdfium" ABSOLUTE)
set(DIL_PDFIUM_DIR "${_dil_pdfium_default}" CACHE PATH
    "Directory holding one subdirectory per platform for dil's PDFium (fetched into it if absent)")

# android-arm64, android-arm, android-x64 under the Android toolchain (from
# ANDROID_ABI); win-x64 on the host, which is what the preview builds as.
# Nothing else is pinned a hash for -- see fetch_pdfium.cmake's list.
function(dil_pdfium_platform out_var)
    if(ANDROID)
        if(ANDROID_ABI STREQUAL "arm64-v8a")
            set(${out_var} "android-arm64" PARENT_SCOPE)
        elseif(ANDROID_ABI STREQUAL "armeabi-v7a")
            set(${out_var} "android-arm" PARENT_SCOPE)
        elseif(ANDROID_ABI STREQUAL "x86_64")
            set(${out_var} "android-x64" PARENT_SCOPE)
        else()
            message(FATAL_ERROR "DIL: PDFIUM has no prebuilt binary pinned for ABI ${ANDROID_ABI}")
        endif()
    elseif(WIN32)
        set(${out_var} "win-x64" PARENT_SCOPE)
    elseif(APPLE AND DIL_PLATFORM STREQUAL "ios")
        # iOS: a dylib per slice, wrapped as an embedded framework by dil_add_pdfium_ios(); this is
        # the first slice, the device's or the simulator's x86_64 one.
        if(DIL_IOS_SDK STREQUAL "device")
            set(${out_var} "ios-device-arm64" PARENT_SCOPE)
        else()
            set(${out_var} "ios-simulator-x64" PARENT_SCOPE)
        endif()
    elseif(APPLE)
        # One universal dylib (arm64 + x86_64) for the universal app.
        set(${out_var} "mac-univ" PARENT_SCOPE)
    elseif(DIL_PLATFORM STREQUAL "linux" OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
        if(DIL_LINUX_ARCH STREQUAL "aarch64" OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
            set(${out_var} "linux-arm64" PARENT_SCOPE)
        else()
            set(${out_var} "linux-x64" PARENT_SCOPE)
        endif()
    else()
        message(FATAL_ERROR "DIL: PDFIUM has no prebuilt binary pinned for this host")
    endif()
endfunction()

# The platform directory (absolute), fetched into if it has to be.
function(dil_pdfium_dir out_var)
    dil_pdfium_platform(_platform)
    get_filename_component(_root "${DIL_PDFIUM_DIR}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    set(_dir "${_root}/${_platform}")
    dil_fetch_pdfium("${_dir}" "${_platform}")
    set(${out_var} "${_dir}" PARENT_SCOPE)
endfunction()

# dil_add_pdfium(<target> <so_out_var>)
#
# Android side: an IMPORTED target for libpdfium.so, linked into <target> (an
# app's main library). <so_out_var> is set to the .so's path, for the caller to
# fold into the SHARED_LIBS manifest that gets it packed into the APK --
# dil_add_pdfium() itself does not know about dil_android_app()'s packaging.
function(dil_add_pdfium target so_out_var)
    if(NOT ANDROID)
        message(FATAL_ERROR "dil_add_pdfium(): this links the Android .so; "
                             "the preview uses dil_add_pdfium_preview() instead")
    endif()

    dil_pdfium_dir(_dir)
    set(_so "${_dir}/lib/libpdfium.so")

    if(NOT TARGET pdfium)
        add_library(pdfium SHARED IMPORTED GLOBAL)
        set_target_properties(pdfium PROPERTIES
            IMPORTED_LOCATION "${_so}"
            INTERFACE_INCLUDE_DIRECTORIES "${_dir}/include")
    endif()

    target_link_libraries(${target} PRIVATE pdfium)
    set(${so_out_var} "${_so}" PARENT_SCOPE)
endfunction()

# dil_add_pdfium_preview(<target> <dll_out_var>)
#
# Host side: pdfium.dll.lib linked into <target> (dil_runtime.dll, so every
# reloaded screen shares one copy), pdfium's headers on its include path.
# <dll_out_var> is set to pdfium.dll's path, for the caller to copy beside
# dil-preview.exe -- see dil/preview/CMakeLists.txt.
function(dil_add_pdfium_preview target dll_out_var)
    dil_pdfium_dir(_dir)
    set(_lib "${_dir}/lib/pdfium.dll.lib")
    set(_dll "${_dir}/bin/pdfium.dll")

    target_link_libraries(${target} PUBLIC "${_lib}")
    target_include_directories(${target} PUBLIC "${_dir}/include")
    set(${dll_out_var} "${_dll}" PARENT_SCOPE)
endfunction()

# dil_add_pdfium_linux(<target> <so_out_var>)
#
# Linux side: libpdfium.so linked into <target> with an rpath of $ORIGIN (it sits beside the binary, in the
# folder and inside the AppImage), pdfium's headers on its include path. <so_out_var> is the .so's path, for
# the build to copy beside the binary.
function(dil_add_pdfium_linux target so_out_var)
    dil_pdfium_dir(_dir)
    set(_so "${_dir}/lib/libpdfium.so")
    if(NOT TARGET pdfium)
        add_library(pdfium SHARED IMPORTED GLOBAL)
        set_target_properties(pdfium PROPERTIES
            IMPORTED_LOCATION "${_so}"
            IMPORTED_NO_SONAME TRUE
            INTERFACE_INCLUDE_DIRECTORIES "${_dir}/include")
    endif()
    target_link_libraries(${target} PRIVATE pdfium)
    target_link_options(${target} PRIVATE "-Wl,-rpath,$ORIGIN" "-Wl,--no-as-needed")
    set(${so_out_var} "${_so}" PARENT_SCOPE)
endfunction()

# dil_add_pdfium_macos(<target> <dylib_out_var>)
#
# Mac side: libpdfium.dylib linked into <target> by @rpath, the rpath being the bundle's
# Contents/Frameworks, where the build copies it and codesign signs it with the app. <dylib_out_var> is its path.
function(dil_add_pdfium_macos target dylib_out_var)
    dil_pdfium_dir(_dir)
    # The prebuilt names itself ./libpdfium.dylib, which a loader resolves against the current directory: a copy in
    # the build tree is renamed @rpath/libpdfium.dylib, and that is what the app links and the bundle carries.
    set(_lib "${CMAKE_BINARY_DIR}/pdfium/libpdfium.dylib")
    if(NOT EXISTS "${_lib}" OR "${_dir}/lib/libpdfium.dylib" IS_NEWER_THAN "${_lib}")
        file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/pdfium")
        file(COPY_FILE "${_dir}/lib/libpdfium.dylib" "${_lib}")
        execute_process(COMMAND install_name_tool -id "@rpath/libpdfium.dylib" "${_lib}" RESULT_VARIABLE _rc)
        if(NOT _rc EQUAL 0)
            message(FATAL_ERROR "DIL: install_name_tool could not rename ${_lib}")
        endif()
    endif()
    if(NOT TARGET pdfium)
        add_library(pdfium SHARED IMPORTED GLOBAL)
        set_target_properties(pdfium PROPERTIES
            IMPORTED_LOCATION "${_lib}"
            IMPORTED_SONAME "@rpath/libpdfium.dylib"
            INTERFACE_INCLUDE_DIRECTORIES "${_dir}/include")
    endif()
    target_link_libraries(${target} PRIVATE pdfium)
    set(${dylib_out_var} "${_lib}" PARENT_SCOPE)
endfunction()

# dil_add_pdfium_ios(<target>)
#
# iOS side: PDFium's prebuilt is a dylib per slice, and iOS takes no loose dylib in a bundle, so it is
# wrapped as pdfium.framework (the binary, renamed, and an Info.plist) in the build directory, linked by @rpath and
# copied into the bundle's Frameworks after the executable is linked. The simulator's x86_64 and arm64 dylibs are
# `lipo`d into one. build-ios.sh signs it with the app.
function(dil_add_pdfium_ios target)
    set(_fw "${CMAKE_BINARY_DIR}/pdfium/pdfium.framework")
    set(_bin "${_fw}/pdfium")
    if(DIL_IOS_SDK STREQUAL "device")
        dil_fetch_pdfium_slice(_dir "ios-device-arm64")
        set(_slices "${_dir}/lib/libpdfium.dylib")
    else()
        set(_slices "")
        if("x86_64" IN_LIST DIL_IOS_ARCHS)
            dil_fetch_pdfium_slice(_d "ios-simulator-x64")
            list(APPEND _slices "${_d}/lib/libpdfium.dylib")
            set(_dir "${_d}")
        endif()
        if("arm64" IN_LIST DIL_IOS_ARCHS)
            dil_fetch_pdfium_slice(_d "ios-simulator-arm64")
            list(APPEND _slices "${_d}/lib/libpdfium.dylib")
            set(_dir "${_d}")
        endif()
    endif()
    if(NOT EXISTS "${_bin}")
        file(MAKE_DIRECTORY "${_fw}")
        list(LENGTH _slices _n)
        if(_n EQUAL 1)
            file(COPY_FILE "${_slices}" "${_bin}")
        else()
            execute_process(COMMAND lipo -create ${_slices} -output "${_bin}" RESULT_VARIABLE _rc)
            if(NOT _rc EQUAL 0)
                message(FATAL_ERROR "DIL: lipo could not join PDFium's slices")
            endif()
        endif()
        execute_process(COMMAND install_name_tool -id "@rpath/pdfium.framework/pdfium" "${_bin}" RESULT_VARIABLE _rc)
        if(NOT _rc EQUAL 0)
            message(FATAL_ERROR "DIL: install_name_tool could not rename ${_bin}")
        endif()
        file(WRITE "${_fw}/Info.plist" "<?xml version=\"1.0\" encoding=\"UTF-8\"?>
<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">
<plist version=\"1.0\"><dict>
<key>CFBundleExecutable</key><string>pdfium</string>
<key>CFBundleIdentifier</key><string>org.dil.pdfium</string>
<key>CFBundleName</key><string>pdfium</string>
<key>CFBundlePackageType</key><string>FMWK</string>
<key>CFBundleShortVersionString</key><string>1.0</string>
<key>CFBundleVersion</key><string>1</string>
<key>MinimumOSVersion</key><string>16.0</string>
</dict></plist>
")
    endif()
    if(NOT TARGET pdfium)
        add_library(pdfium SHARED IMPORTED GLOBAL)
        set_target_properties(pdfium PROPERTIES
            IMPORTED_LOCATION "${_bin}"
            IMPORTED_SONAME "@rpath/pdfium.framework/pdfium"
            INTERFACE_INCLUDE_DIRECTORIES "${_dir}/include")
    endif()
    target_link_libraries(${target} PRIVATE pdfium)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_BUNDLE_DIR:${target}>/Frameworks"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${_fw}" "$<TARGET_BUNDLE_DIR:${target}>/Frameworks/pdfium.framework"
        COMMENT "embedding pdfium.framework")
endfunction()

# One platform slice's directory, fetched if absent (dil_pdfium_dir() names only the one the host is built for).
function(dil_fetch_pdfium_slice out_var platform)
    get_filename_component(_root "${DIL_PDFIUM_DIR}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    set(_dir "${_root}/${platform}")
    dil_fetch_pdfium("${_dir}" "${platform}")
    set(${out_var} "${_dir}" PARENT_SCOPE)
endfunction()
