# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.20)
project(xwpad VERSION 0.1.0 LANGUAGES C CXX)
if(WIN32)
  enable_language(RC)
endif()

option(XWPAD_BUILD_TESTS "Build the offline tests" ON)
option(XWPAD_SANITIZE "Build the tests with address and undefined behaviour sanitizers" ON)
option(XWPAD_STATIC_MBEDTLS "Link Mbed TLS statically, for packages that run on several distributions" OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
list(APPEND CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/cmake)

# --- devourer (userspace Wi-Fi driver) ---------------------------------------
set(DEVOURER ${CMAKE_SOURCE_DIR}/third_party/devourer)
if(NOT EXISTS ${DEVOURER}/CMakeLists.txt)
  message(FATAL_ERROR "Submodules are missing, run: git submodule update --init")
endif()
# Only the RTL8812AU and RTL8814AU are needed.
foreach(chip JAGUAR2_8822B JAGUAR2_8821C JAGUAR3_8822C JAGUAR3_8822E 8733B KESTREL_8852B KESTREL_8852C)
  set(DEVOURER_${chip} OFF CACHE BOOL "" FORCE)
endforeach()
# The patches are applied once at configure time; the submodule itself stays on an upstream commit.
find_package(Git REQUIRED)
function(patch_devourer name)
  set(patch ${CMAKE_SOURCE_DIR}/patches/${name})
  execute_process(COMMAND ${GIT_EXECUTABLE} apply --reverse --check --ignore-whitespace ${patch}
    WORKING_DIRECTORY ${DEVOURER} RESULT_VARIABLE applied OUTPUT_QUIET ERROR_QUIET)
  if(NOT applied EQUAL 0)
    execute_process(COMMAND ${GIT_EXECUTABLE} apply --ignore-whitespace ${patch}
      WORKING_DIRECTORY ${DEVOURER} RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
      message(FATAL_ERROR "Cannot apply ${patch} to devourer")
    endif()
    message(STATUS "devourer: ${name} applied")
  endif()
endfunction()
# RTL8814AU: wait for power-on, load the firmware on a cold chip, deliver transmit reports.
patch_devourer(devourer-rtl8814au.patch)
if(WIN32)
  # libusb's WinUSB backend rejects LIBUSB_TRANSFER_ADD_ZERO_PACKET, which makes every transmission fail.
  patch_devourer(devourer-winusb-zlp.patch)
endif()
add_subdirectory(${DEVOURER} devourer EXCLUDE_FROM_ALL)
if(WIN32)  # devourer's HAL headers need windows.h first, not every source takes care of that
  target_compile_options(devourer PRIVATE -include windows.h)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(USB REQUIRED IMPORTED_TARGET libusb-1.0)
find_package(MbedCrypto REQUIRED)
find_package(Threads REQUIRED)

# --- Platform-independent core -----------------------------------------------
set(core_sources
  src/core/controller.cpp
  src/core/crypto.cpp
  src/core/devinfo.cpp
  src/core/diag.cpp
  src/core/gip_auth.cpp
  src/core/headset.cpp
  src/core/hub.cpp
  src/core/radio.cpp
  src/core/util.cpp
  ${DEVOURER}/examples/common/env_config.cpp)

add_library(xwpad-deps INTERFACE)
target_include_directories(xwpad-deps INTERFACE src/core ${DEVOURER}/src ${DEVOURER}/examples/common)
target_link_libraries(xwpad-deps INTERFACE devourer MbedCrypto::MbedCrypto PkgConfig::USB Threads::Threads)
if(WIN32)
  target_link_libraries(xwpad-deps INTERFACE ws2_32)
endif()
target_compile_options(xwpad-deps INTERFACE -Wall)

add_library(xwpad-core STATIC ${core_sources})
target_link_libraries(xwpad-core PUBLIC xwpad-deps)

# --- Linux -------------------------------------------------------------------
if(CMAKE_SYSTEM_NAME STREQUAL Linux)
  add_executable(xwpad src/linux/main.cpp src/linux/gamepad.cpp src/linux/audio.cpp)
  target_link_libraries(xwpad PRIVATE xwpad-core)
endif()

# --- Windows -----------------------------------------------------------------
if(WIN32)
  set(VIGEM ${CMAKE_SOURCE_DIR}/third_party/ViGEmClient)
  add_library(vigem STATIC ${VIGEM}/src/ViGEmClient.cpp)
  target_include_directories(vigem PUBLIC ${VIGEM}/include)
  target_link_libraries(vigem PUBLIC setupapi)
  if(CMAKE_CROSSCOMPILING)  # MinGW headers are lower case, ViGEmClient includes <Windows.h> and <SetupAPI.h>
    foreach(header Windows SetupAPI)
      string(TOLOWER ${header} lower)
      file(WRITE ${CMAKE_BINARY_DIR}/include-case/${header}.h "#include <${lower}.h>\n")
    endforeach()
    target_include_directories(vigem PUBLIC ${CMAKE_BINARY_DIR}/include-case)
  endif()

  add_executable(xwpad src/windows/main.cpp src/windows/gamepad.cpp src/windows/audio.cpp
    src/windows/adapter.cpp ${CMAKE_BINARY_DIR}/generated/xwpad.rc)
  configure_file(packaging/windows/xwpad.rc.in ${CMAKE_BINARY_DIR}/generated/xwpad.rc @ONLY)
  # packaging/adapters.txt as C++ initializers
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS packaging/adapters.txt)
  file(STRINGS packaging/adapters.txt adapters REGEX "^[0-9a-f]")
  set(adapters_inc "")
  foreach(line ${adapters})
    string(REGEX REPLACE "^(....):(....) ([^ ]+) ([^ ]+)$" "{0x\\1, 0x\\2, \"\\3\", \"\\4\"},\n" line "${line}")
    string(APPEND adapters_inc "${line}")
  endforeach()
  file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/generated/adapters.inc CONTENT "${adapters_inc}" @ONLY)
  target_include_directories(xwpad PRIVATE ${CMAKE_BINARY_DIR}/generated)
  target_link_libraries(xwpad PRIVATE xwpad-core vigem ole32 winmm shell32 advapi32 user32 setupapi cfgmgr32 iphlpapi)
  target_link_options(xwpad PRIVATE -static -mwindows)

  # <build>/package contains everything that has to be copied to the target machine.
  set(package ${CMAKE_BINARY_DIR}/package)
  find_file(LIBUSB_DLL libusb-1.0.dll PATHS ${WIN_SYSROOT}/mingw64/bin ENV PATH)
  add_custom_command(TARGET xwpad POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${package}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:xwpad> ${LIBUSB_DLL}
      ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/THIRD_PARTY.md ${package}/
    VERBATIM)
endif()

# --- Tests -------------------------------------------------------------------
if(XWPAD_BUILD_TESTS)
  enable_testing()
  # The core is compiled a second time so that the sanitizers cover it.
  foreach(test selftest crypto_test)
    add_executable(${test} tests/${test}.cpp ${core_sources})
    target_link_libraries(${test} PRIVATE xwpad-deps)
    if(XWPAD_SANITIZE AND NOT WIN32)
      target_compile_options(${test} PRIVATE -g -fsanitize=address,undefined)
      target_link_options(${test} PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME xwpad.${test} COMMAND ${test})
  endforeach()
  # devourer registers its own tests, which are not built here. This target runs only ours.
  add_custom_target(check COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure -R "^xwpad\\." DEPENDS selftest crypto_test
    USES_TERMINAL VERBATIM)
endif()
