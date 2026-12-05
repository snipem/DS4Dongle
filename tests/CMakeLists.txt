# Host unit tests for the DS4Dongle firmware. Built with the native compiler
# (NOT the ARM toolchain / Pico SDK): `make test` from the repo root, or
#   cmake -S tests -B build/tests -G Ninja && cmake --build build/tests && ctest --test-dir build/tests
#
# Firmware sources compile unchanged: the headers in fakes/ shadow the Pico SDK
# and TinyUSB headers they include, and route every hardware call into a fake
# the tests control (see fakes/fake_hw.h).

cmake_minimum_required(VERSION 3.16)
project(ds4_host_tests CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../src)

add_executable(ds4_tests
        test_main.cpp
        fakes/fake_hw.cpp
        ${SRC}/config_rules.cpp
        test_ds4_proto.cpp
        test_xinput_proto.cpp
        test_config.cpp
        # These include the firmware .cpp directly so the tests can reset the
        # module's file-static state between cases.
        test_wake.cpp
        test_ps_shortcut.cpp
        test_usb_audio.cpp
)

# fakes/ first: it must win over anything the real SDK would provide.
target_include_directories(ds4_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/fakes
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${SRC}
)

# Same feature switches as the firmware build (CMakeLists.txt at the root).
target_compile_definitions(ds4_tests PRIVATE ENABLE_WAKE_HID OPINIONATED=0)
# The firmware builds with -fsigned-char (ARM's char is unsigned by default).
target_compile_options(ds4_tests PRIVATE -fsigned-char -Wall -Wno-unused-variable -Wno-unused-function)

# MinGW: link the C++ runtime statically, so the binary does not pick up a
# different libstdc++-6.dll from PATH (e.g. Git for Windows' own MinGW).
if (MINGW)
    target_link_options(ds4_tests PRIVATE -static)
endif ()

option(DS4_TESTS_SANITIZE "Build the host tests with ASan + UBSan" OFF)
if (DS4_TESTS_SANITIZE)
    target_compile_options(ds4_tests PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(ds4_tests PRIVATE -fsanitize=address,undefined)
endif ()

enable_testing()
add_test(NAME firmware_unit_tests COMMAND ds4_tests)

# Firmware <-> host-tool contract: Config_body layout and protocol constants
# must match tools/config_tool.py and tools/config_web.html.
find_package(Python3 COMPONENTS Interpreter)
if (Python3_Interpreter_FOUND)
    add_test(NAME config_layout_contract
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_config_layout.py)
endif ()
