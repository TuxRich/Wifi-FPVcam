# FPVCam: the parts built with Microsoft's compiler (the camera source, the tray app, the driver helper and the
# test tool). The radio engine is a separate build with MSYS2 GCC: see engine/CMakeLists.txt and build.ps1.
# SPDX-License-Identifier: GPL-2.0-only
cmake_minimum_required(VERSION 3.24)
project(FPVCam VERSION 0.1.0 LANGUAGES C CXX)

if(NOT MSVC)
  message(FATAL_ERROR "This is the MSVC build (run it from a Visual Studio developer prompt, or use build.ps1). "
                      "The engine alone builds with MSYS2 GCC: engine/CMakeLists.txt.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Static C runtime: nothing to install beside the programs, and the camera source is loaded into Windows services.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options(/W4 /permissive- /utf-8 /MP)
add_compile_definitions(UNICODE _UNICODE _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A00000C _CRT_SECURE_NO_WARNINGS)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

add_subdirectory(vcam)
add_subdirectory(tools)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/app/CMakeLists.txt)
  add_subdirectory(app)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/driver/CMakeLists.txt)
  add_subdirectory(driver)
endif()
