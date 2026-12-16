# FPVCamDriver.exe: the elevated helper that puts Windows' WinUSB driver on an adapter (what Zadig is used for) and
# takes it off again. It is a program of its own, not part of FPVCam.exe, for two reasons: the tray program stays
# unelevated, and libwdi (LGPL-3) cannot be linked into a program with the GPL-2.0-only radio code.
#
# libwdi has no CMake build; this follows its Visual Studio solution: build its installer, embed that and the
# driver files in a generated header with its embedder, then build the library.
# SPDX-License-Identifier: GPL-2.0-or-later

set(WDI ${CMAKE_SOURCE_DIR}/third_party/libwdi/libwdi)
if(NOT EXISTS ${WDI}/libwdi.c)
  message(FATAL_ERROR "third_party/libwdi is missing: git submodule update --init third_party/libwdi")
endif()

set(FPVCAM_WDK_DIR "${CMAKE_SOURCE_DIR}/tools/wdk8/Windows Kits/8.0" CACHE PATH
    "Microsoft's WDK 8.0 redistributable components (scripts/fetch-wdk-redist.ps1)")
if(NOT EXISTS "${FPVCAM_WDK_DIR}/redist/wdf/x64/winusbcoinstaller2.dll")
  message(FATAL_ERROR "The WDK 8.0 redistributable is not in ${FPVCAM_WDK_DIR}: run scripts/fetch-wdk-redist.ps1")
endif()

# libwdi is other people's C: its own warning level, not ours.
get_directory_property(_opts COMPILE_OPTIONS)
list(REMOVE_ITEM _opts /W4 /permissive-)
set_directory_properties(PROPERTIES COMPILE_OPTIONS "${_opts}")

# (libwdi's own msvc/stdint.h, which we do not use, is where its Visual Studio build gets ssize_t from)
add_compile_definitions(ssize_t=__int64)

set(GEN ${CMAKE_CURRENT_BINARY_DIR}/libwdi_gen)
file(MAKE_DIRECTORY ${GEN})
configure_file(libwdi_config/config.h.in ${GEN}/config.h @ONLY)
configure_file(libwdi_config/build64.h ${GEN}/build64.h COPYONLY)

# 1. the installer libwdi runs to do the installation (it is embedded in the library, and unpacked at run time)
set(INSTALLER_DIR ${GEN}/x64/$<IF:$<CONFIG:Debug>,Debug,Release>/helper)  # where libwdi's embedder.h looks
add_executable(wdi_installer ${WDI}/installer.c)
set_target_properties(wdi_installer PROPERTIES OUTPUT_NAME installer_x64 RUNTIME_OUTPUT_DIRECTORY ${INSTALLER_DIR})
target_include_directories(wdi_installer PRIVATE ${GEN} ${WDI})
target_compile_options(wdi_installer PRIVATE /W3)
target_link_libraries(wdi_installer PRIVATE newdev setupapi)

# 2. the embedder: turns the installer, the co-installers and the .inf templates into embedded.h
add_executable(wdi_embedder ${WDI}/embedder.c)
set_target_properties(wdi_embedder PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${GEN})
target_include_directories(wdi_embedder PRIVATE ${GEN} ${WDI})
target_compile_options(wdi_embedder PRIVATE /W3)
target_compile_definitions(wdi_embedder PRIVATE SOLUTIONDIR="${GEN}")
add_custom_command(
  OUTPUT ${GEN}/embedded.h
  COMMAND wdi_embedder ${GEN}/embedded.h
  WORKING_DIRECTORY ${WDI}  # the .inf.in and .cat.in templates are named relative to it
  DEPENDS wdi_embedder wdi_installer ${WDI}/embedder_files.h ${WDI}/winusb.inf.in ${WDI}/winusb.cat.in
          ${GEN}/config.h
  COMMENT "libwdi: embedding the driver files"
  VERBATIM)

# 3. the library
add_library(wdi STATIC
  ${WDI}/libwdi.c
  ${WDI}/libwdi_dlg.c
  ${WDI}/logging.c
  ${WDI}/pki.c
  ${WDI}/tokenizer.c
  ${WDI}/vid_data.c
  ${GEN}/embedded.h)
target_include_directories(wdi PRIVATE ${GEN} PUBLIC ${WDI})
target_compile_options(wdi PRIVATE /W3)
target_compile_definitions(wdi PRIVATE _LIB)
target_link_libraries(wdi PUBLIC setupapi newdev ole32 advapi32 crypt32 wintrust shell32 user32 gdi32 comctl32 version)

# 4. the helper
add_executable(FPVCamDriver WIN32 main.cpp driver.rc driver.manifest)
target_compile_options(FPVCamDriver PRIVATE /W4 /permissive-)
target_compile_definitions(FPVCamDriver PRIVATE NOMINMAX FPVCAM_VERSION_WTEXT=L"${PROJECT_VERSION}")
string(REPLACE "." "," FPVCAM_VERSION_COMMA "${PROJECT_VERSION}.0")
set_source_files_properties(driver.rc PROPERTIES
  COMPILE_DEFINITIONS "FPVCAM_VERSION_COMMA=${FPVCAM_VERSION_COMMA};FPVCAM_VERSION_TEXT=\"${PROJECT_VERSION}\"")
target_link_libraries(FPVCamDriver PRIVATE wdi cfgmgr32)
# (the manifest asks for administrator rights: no /MANIFESTUAC from the linker beside it)
target_link_options(FPVCamDriver PRIVATE /MANIFESTUAC:NO)

# 5. the same code without the request for administrator rights and without acting: says what the helper would do
add_executable(fpvcam_driverprobe main.cpp)
target_compile_options(fpvcam_driverprobe PRIVATE /W4 /permissive-)
target_compile_definitions(fpvcam_driverprobe PRIVATE NOMINMAX FPVCAM_DRIVER_PROBE FPVCAM_VERSION_WTEXT=L"${PROJECT_VERSION}")
target_link_libraries(fpvcam_driverprobe PRIVATE wdi cfgmgr32)
