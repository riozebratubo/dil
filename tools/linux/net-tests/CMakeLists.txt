#
# dil::net on Linux: the platform-free suites, the HTTP/1.1 and WebSocket suites over
# POSIX sockets, and the libcurl backend against local servers. Built by run.sh with the Linux toolchain
# (dil/cmake/linux-clang.cmake), for x86_64 and for aarch64 (which run under qemu):
#
#     cmake -S tools/linux/net-tests -B build/net-tests-<arch> -G Ninja \
#           -DCMAKE_TOOLCHAIN_FILE=dil/cmake/linux-clang.cmake -DDIL_LINUX_ARCH=<arch>
#
# The suites in tests/net-core and tests/net-http build unchanged: shim/winsock_connector.h is first on their include
# path and is the POSIX connector. Each suite is its own executable, as the PowerShell scripts build them.
#
# On a Mac the same suites build natively with Xcode's clang: the system libcurl is dlopen'd from the
# shared cache, and reachability is NWPathMonitor (dil_net_status_apple.mm) instead of NetworkManager.
cmake_minimum_required(VERSION 3.22)
if(APPLE)
    project(dil_net_linux_tests CXX OBJCXX)
else()
    project(dil_net_linux_tests CXX)
endif()

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${REPO}/dil/test/dil_test.cmake")
_dil_test_libraries()

set(NET ${REPO}/dil/net)
set(RT  ${REPO}/dil/runtime)

# The sources every suite that talks HTTP shares.
set(CORE ${NET}/dil_net.cpp ${NET}/dil_net_body.cpp ${RT}/dil_log.cpp)
set(CLIENT ${NET}/dil_net_client.cpp ${NET}/dil_net_cookies.cpp ${NET}/dil_net_psl.cpp ${RT}/dil_inflate.cpp
           ${RT}/dil_settings.cpp)
set(H1 ${NET}/dil_net_digest.cpp ${NET}/dil_net_ntlm.cpp ${NET}/dil_net_proxyauth.cpp ${NET}/dil_net_h1.cpp)
set(WS ${NET}/dil_net_ws.cpp ${NET}/dil_net_ws_frame.cpp ${NET}/dil_net_ws_stream.cpp)
# The Linux backend: libcurl through dlopen, our own D-Bus client for NetworkManager.
set(STUB ${CMAKE_CURRENT_LIST_DIR}/app_state_stub.cpp)
# -DDIL_NET_BACKEND=apple: the NSURLSession backend (dil_net_apple.mm, the one iOS ships) instead of libcurl,
# so the same suites check it on the Mac; run.sh --backend apple. `CURLBACKEND` stays the name of "the platform's backend".
if(APPLE AND DIL_NET_BACKEND STREQUAL "apple")
    set(CURLBACKEND ${NET}/dil_net_apple.mm ${NET}/dil_net_ws_apple.mm ${NET}/dil_net_status_apple.mm
                    ${NET}/dil_net_status.cpp ${NET}/dil_net_ws_stream.cpp ${NET}/dil_net_ws_frame.cpp)
    set_source_files_properties(${NET}/dil_net_apple.mm ${NET}/dil_net_ws_apple.mm ${NET}/dil_net_status_apple.mm
                                PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    set(SYSLIBS "-framework Foundation" "-framework Network" "-framework Security" "-framework CFNetwork")
elseif(APPLE)
    set(CURLBACKEND ${NET}/dil_net_curl.cpp ${NET}/dil_net_ws_curl.cpp ${NET}/dil_net_status_apple.mm
                    ${NET}/dil_net_status.cpp ${NET}/dil_net_ws_stream.cpp ${NET}/dil_net_ws_frame.cpp ${REPO}/dil/support/dil_dl.cpp)
    set_source_files_properties(${NET}/dil_net_status_apple.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    set(SYSLIBS "-framework Foundation" "-framework Network")
else()
    set(CURLBACKEND ${NET}/dil_net_curl.cpp ${NET}/dil_net_ws_curl.cpp ${NET}/dil_net_status_linux.cpp
                    ${NET}/dil_net_status.cpp ${NET}/dil_net_ws_stream.cpp ${NET}/dil_net_ws_frame.cpp ${REPO}/dil/support/dil_dl.cpp ${REPO}/dil/support/dil_dbus.cpp)
    set(SYSLIBS m dl pthread rt)
endif()

function(net_test name)
    cmake_parse_arguments(T "SHIM" "" "SOURCES" ${ARGN})
    add_executable(${name} ${T_SOURCES})
    _dil_test_options(${name})
    target_link_libraries(${name} PRIVATE dil_test dil_test_main ${SYSLIBS})
    if(T_SHIM)
        target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/shim ${REPO}/tests/net-http)
    endif()
    target_compile_options(${name} PRIVATE -Wno-unused-parameter)
endfunction()

set(V13 ${REPO}/tests/net-core)
set(N2  ${REPO}/tests/net-http)

# --- platform-free: the core against fake backends, the jar, the cache, JSON ---------------------------------------
net_test(net_unit_dtest SOURCES ${V13}/net_unit_dtest.cpp ${CORE} ${CLIENT} ${NET}/dil_net_status.cpp)
net_test(cookies_dtest SOURCES ${N2}/cookies_dtest.cpp ${CORE} ${CLIENT})
net_test(cache_dtest SOURCES ${N2}/cache_dtest.cpp ${CORE} ${CLIENT} ${NET}/dil_net_cache.cpp)
net_test(json_unit_dtest SOURCES ${V13}/json_unit_dtest.cpp ${REPO}/dil/json/dil_json.cpp
         ${REPO}/dil/json/dil_json_net.cpp ${RT}/dil_log.cpp)
net_test(json_stream_dtest SOURCES ${N2}/json_stream_dtest.cpp ${REPO}/dil/json/dil_json.cpp
         ${REPO}/dil/json/dil_json_stream.cpp ${RT}/dil_log.cpp)

# --- HTTP/1.1 over a byte stream, and WebSocket, over POSIX sockets, against the Python servers ------------------
# The quote-include of winsock_connector.h finds the file beside the source first, so the suites are copied
# next to the POSIX shim.
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/gen)
file(COPY ${CMAKE_CURRENT_LIST_DIR}/shim/winsock_connector.h ${N2}/proxy_dtest.cpp ${N2}/ws_dtest.cpp
     DESTINATION ${CMAKE_BINARY_DIR}/gen)
net_test(proxy_dtest SOURCES ${CMAKE_BINARY_DIR}/gen/proxy_dtest.cpp ${CORE} ${H1})
net_test(ws_dtest SOURCES ${CMAKE_BINARY_DIR}/gen/ws_dtest.cpp ${CORE} ${CLIENT} ${H1} ${WS})

# --- the libcurl backend ---------------------------------------------------------------------------------------------
net_test(curl_proxy_dtest SOURCES ${N2}/winhttp_proxy_dtest.cpp ${CORE} ${H1} ${CURLBACKEND} ${STUB})
net_test(pin_leak_dtest SOURCES ${CMAKE_CURRENT_LIST_DIR}/pin_leak_curl_dtest.cpp ${CORE} ${H1} ${CURLBACKEND})
net_test(net_curl_local_dtest SOURCES ${CMAKE_CURRENT_LIST_DIR}/net_curl_local_dtest.cpp ${CORE} ${CLIENT} ${H1} ${WS}
         ${CURLBACKEND} ${NET}/dil_net_watchdog.cpp)
net_test(net_curl_live_dtest SOURCES ${CMAKE_CURRENT_LIST_DIR}/net_curl_live_dtest.cpp ${CORE} ${CLIENT} ${H1} ${WS}
         ${CURLBACKEND})
net_test(ws_curl_dtest SOURCES ${CMAKE_CURRENT_LIST_DIR}/ws_curl_dtest.cpp ${CORE} ${CLIENT} ${H1} ${WS}
         ${CURLBACKEND} ${STUB})
if(NOT APPLE)
    net_test(net_status_linux_dtest SOURCES ${CMAKE_CURRENT_LIST_DIR}/net_status_linux_dtest.cpp ${CORE} ${CLIENT}
             ${H1} ${CURLBACKEND})
endif()
