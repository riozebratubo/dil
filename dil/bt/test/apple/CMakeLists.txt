# dil-test: macos-only (it needs CoreBluetooth and Foundation to link, though it never touches the radio)
#
# dil::bt's CoreBluetooth backend, tested against a fake central: the Hub
# (dil_bt_apple.mm's logic, from scan to notify, on its own serial dispatch queue) driven through the same
# apple::Central interface CoreBluetooth sits behind, with apple::set_platform() putting the fake in. The shape of
# the BlueZ mock suite (dil/bt/test). A desktop project of its own, with no DIL_PLATFORM.
#
#   cmake -S dil/bt/test/apple -B build/dt-bt-apple -G Ninja
#   cmake --build build/dt-bt-apple && (cd build/dt-bt-apple && ctest --output-on-failure)
#
# Under a sanitizer, in a build directory of its own:
#
#   cmake -S dil/bt/test/apple -B build/dt-bt-apple-asan -G Ninja -DDIL_BT_SANITIZE=address
#   cmake -S dil/bt/test/apple -B build/dt-bt-apple-tsan -G Ninja -DDIL_BT_SANITIZE=thread
#
cmake_minimum_required(VERSION 3.20)
project(dil_bt_apple_test CXX OBJCXX)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)

if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET 12.0)
endif()

set(DIL_BT_SANITIZE "" CACHE STRING "address, thread, or empty")
if(DIL_BT_SANITIZE)
    add_compile_options(-fsanitize=${DIL_BT_SANITIZE} -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=${DIL_BT_SANITIZE})
endif()

include("${REPO}/dil/test/dil_test.cmake")

# What sits beside the backend in an app: uuid() and power_name(), and Link on top of it.
add_library(dil_bt_common STATIC
    "${REPO}/dil/bt/dil_bt.cpp"
    "${REPO}/dil/bt/dil_bt_link.cpp")
target_compile_features(dil_bt_common PUBLIC cxx_std_17)
target_include_directories(dil_bt_common PUBLIC "${REPO}")
target_compile_options(dil_bt_common PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)

# apple_test.mm #includes dil_bt_apple.mm, so the fake reaches the Central interface and the hooks without a
# header of their own; the backend is compiled with the app's flags (ARC, no exceptions, no RTTI).
dil_add_test(apple_bt_test SOURCES apple_bt_test.mm LIBS dil_bt_common LABELS bt)
target_compile_options(apple_bt_test PRIVATE -fobjc-arc -fno-exceptions -fno-rtti -Wall -Wextra)
target_link_libraries(apple_bt_test PRIVATE "-framework CoreBluetooth" "-framework Foundation")
