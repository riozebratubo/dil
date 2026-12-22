# Toolchain file for the iPhone and iPad: Xcode's clang against the iOS or the
# iOS Simulator SDK, iOS 16 or later. tools/ios/build-ios.sh passes:
#
#   -DCMAKE_TOOLCHAIN_FILE=dil/cmake/ios-clang.cmake -DDIL_IOS_SDK=simulator|device [-DDIL_IOS_ARCHS="x86_64;arm64"]
#
# A device build is arm64 alone; a simulator build is x86_64 + arm64 (decision 3, Q3), so the same app runs in the
# simulator of an Intel Mac and of an Apple Silicon one. No Xcode project: CMake with Ninja assembles the bundle.
# try_compile re-reads this file in a project of its own: hand it the choices, and let it make a library, not an
# executable (a signed one is not something a configure check can make).
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES DIL_IOS_SDK DIL_IOS_ARCHS)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
if(NOT DIL_IOS_SDK)
    set(DIL_IOS_SDK simulator)
endif()
if(NOT DIL_IOS_SDK MATCHES "^(simulator|device)$")
    message(FATAL_ERROR "DIL_IOS_SDK is simulator or device")
endif()
set(CMAKE_SYSTEM_NAME iOS)
if(DIL_IOS_SDK STREQUAL "device")
    set(CMAKE_OSX_SYSROOT iphoneos CACHE STRING "" FORCE)
    if(NOT DIL_IOS_ARCHS)
        set(DIL_IOS_ARCHS "arm64")
    endif()
else()
    set(CMAKE_OSX_SYSROOT iphonesimulator CACHE STRING "" FORCE)
    if(NOT DIL_IOS_ARCHS)
        set(DIL_IOS_ARCHS "x86_64;arm64")
    endif()
endif()
set(CMAKE_OSX_ARCHITECTURES "${DIL_IOS_ARCHS}" CACHE STRING "" FORCE)
set(CMAKE_OSX_DEPLOYMENT_TARGET "16.0" CACHE STRING "" FORCE)
# swiftc (dil_ios.cmake's enable_language(Swift), for AlarmKit's bridge) targets the host unless told: say which
# iOS it is for, or its configure check compiles for macOS against the iPhone SDK and fails.
list(GET DIL_IOS_ARCHS 0 _dil_swift_arch)
if(DIL_IOS_SDK STREQUAL "device")
    set(CMAKE_Swift_COMPILER_TARGET "${_dil_swift_arch}-apple-ios16.0")
else()
    set(CMAKE_Swift_COMPILER_TARGET "${_dil_swift_arch}-apple-ios16.0-simulator")
endif()
set(DIL_PLATFORM ios CACHE INTERNAL "")
set(DIL_IOS_SDK "${DIL_IOS_SDK}" CACHE INTERNAL "")
set(DIL_IOS_ARCHS "${DIL_IOS_ARCHS}" CACHE INTERNAL "")

# DIL_IOS says "the iPhone and iPad" to every file, headless test programs included (a bare __APPLE__ is the Mac too).
set(CMAKE_C_FLAGS_INIT   "-DDIL_IOS=1")
set(CMAKE_CXX_FLAGS_INIT "-DDIL_IOS=1")
set(CMAKE_OBJC_FLAGS_INIT   "-DDIL_IOS=1")
set(CMAKE_OBJCXX_FLAGS_INIT "-DDIL_IOS=1")

find_program(_dil_clang   NAMES clang   PATHS /usr/bin NO_DEFAULT_PATH)
find_program(_dil_clangxx NAMES clang++ PATHS /usr/bin NO_DEFAULT_PATH)
if(NOT _dil_clang OR NOT _dil_clangxx)
    message(FATAL_ERROR "DIL: Xcode's clang not found (xcode-select --install; tools/ios/bootstrap.sh)")
endif()
set(CMAKE_C_COMPILER      "${_dil_clang}")
set(CMAKE_CXX_COMPILER    "${_dil_clangxx}")
set(CMAKE_OBJCXX_COMPILER "${_dil_clangxx}")
set(CMAKE_OBJC_COMPILER   "${_dil_clang}")
