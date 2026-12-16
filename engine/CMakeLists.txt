# FPVCam radio engine: kepyur's radio (with wifi-sdr, devourer and libusb) as fpvcam_engine.dll, and fpvcam_cli.
#
# This part builds with GCC from MSYS2 UCRT64: kepyur's DSP code uses GCC/Clang extensions that MSVC lacks. The
# rest of FPVCam (the top-level CMakeLists.txt) builds with MSVC and loads this DLL through its C API.
# build.ps1 drives both.
#
# SPDX-License-Identifier: GPL-2.0-only
cmake_minimum_required(VERSION 3.22)
project(fpvcam_engine C CXX)

if(NOT MINGW)
  message(FATAL_ERROR "The engine builds with MSYS2 UCRT64 GCC (run build.ps1, or cmake from a UCRT64 shell).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(FPVCAM_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(KEPYUR_ROOT ${FPVCAM_ROOT}/third_party/kepyur)
if(NOT EXISTS ${KEPYUR_ROOT}/third_party/wifi-sdr/external/devourer/CMakeLists.txt)
  message(FATAL_ERROR "kepyur and its submodules are missing: git submodule update --init --recursive "
                      "(third_party/libusb is not needed)")
endif()

# The decoders are vector code. x86-64-v3 (AVX2 + FMA, any PC CPU since about 2015) roughly halves their load
# against the plain x86-64 baseline; fpv_init refuses to start on a CPU without it. Empty: the baseline.
set(FPVCAM_MARCH "x86-64-v3" CACHE STRING "GCC -march for the engine (empty: x86-64 baseline)")
if(FPVCAM_MARCH)
  add_compile_options(-march=${FPVCAM_MARCH})
endif()
add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
# GCC checks printf formats against the old msvcrt rules on Windows and so flags every %zu in kepyur; the UCRT
# this is built for handles them.
add_compile_options(-Wno-format)

# wifi-sdr assembles the programs that run on the Wi-Fi chip with GNU binutils for MIPS
# (scripts/build-mips-binutils.sh builds them into tools/mipsel).
set(_mips ${FPVCAM_ROOT}/tools/mipsel/bin/mipsel-linux-gnu-)
if(NOT DEFINED ENV{KEPYUR_MIPS_PREFIX} AND NOT MIPS_AS)
  if(NOT EXISTS ${_mips}as.exe)
    message(FATAL_ERROR "mipsel binutils not found in tools/mipsel: run scripts/build-mips-binutils.sh first")
  endif()
  set(MIPS_AS ${_mips}as.exe CACHE FILEPATH "")
  set(MIPS_LD ${_mips}ld.exe CACHE FILEPATH "")
  set(MIPS_OBJCOPY ${_mips}objcopy.exe CACHE FILEPATH "")
endif()

# Take static libraries where there is a choice (libusb above all), so the engine is one DLL that needs nothing
# from MSYS2 at run time.
set(CMAKE_FIND_LIBRARY_SUFFIXES .a)

# kepyur's own tools and tests are defined but not built unless asked for by name
# (ninja kp_decoder_tests kp_radio_unit ...).
add_subdirectory(${KEPYUR_ROOT}/native kepyur EXCLUDE_FROM_ALL)

# The few POSIX calls MinGW lacks: shim headers ahead of the system's, so kepyur's and wifi-sdr's sources
# compile as they are.
find_package(PkgConfig REQUIRED)
pkg_check_modules(FPVCAM_USB REQUIRED IMPORTED_TARGET libusb-1.0)
add_library(fpvcam_compat STATIC compat/compat_win.cpp)
target_link_libraries(fpvcam_compat PUBLIC PkgConfig::FPVCAM_USB)
foreach(t kepyur_radio wsdrcore)
  target_include_directories(${t} BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/compat)
  target_link_libraries(${t} PUBLIC fpvcam_compat)
endforeach()
# Of kepyur's own tests, scripts/engine-tests.sh builds and runs the ones that need no adapter. Two are left out:
# kp_radio_unit also tests Linux's core pinning (/sys cpufreq), and kp_pending_picture_test is built with
# sanitizers that MinGW lacks.
# gmtime_r (wifi-sdr's recording.cpp): MinGW's <time.h> has it behind this switch.
target_compile_definitions(wsdrcore PRIVATE _POSIX_THREAD_SAFE_FUNCTIONS=200112L)

add_library(fpvcam_engine SHARED engine.cpp)
set_target_properties(fpvcam_engine PROPERTIES PREFIX "")
target_compile_definitions(fpvcam_engine PRIVATE FPVCAM_ENGINE_BUILD)
target_compile_options(fpvcam_engine PRIVATE -O2 -Wall -Wextra)
target_link_libraries(fpvcam_engine PRIVATE kepyur_radio winmm)
# -static: libstdc++, winpthreads and libusb go inside the DLL, so it runs without MSYS2 on the machine
target_link_options(fpvcam_engine PRIVATE -static)

add_executable(fpvcam_cli fpvcam_cli.cpp)
target_compile_options(fpvcam_cli PRIVATE -O2 -Wall -Wextra)
target_link_libraries(fpvcam_cli PRIVATE fpvcam_engine)
target_link_options(fpvcam_cli PRIVATE -static)
