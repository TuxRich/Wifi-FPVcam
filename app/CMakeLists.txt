# FPVCam.exe: the tray program. It loads fpvcam_engine.dll (built separately with GCC) at run time.
# SPDX-License-Identifier: GPL-2.0-only
add_executable(FPVCam WIN32
  main.cpp
  settings_dlg.cpp
  radio_controller.cpp
  video_out.cpp
  vcam_host.cpp
  devices.cpp
  engine.cpp
  config.cpp
  applog.cpp
  app.rc
  app.manifest)

string(REPLACE "." "," FPVCAM_VERSION_COMMA "${PROJECT_VERSION}.0")
target_compile_definitions(FPVCam PRIVATE
  FPVCAM_VERSION_WTEXT=L"${PROJECT_VERSION}"
  NOMINMAX)
set_source_files_properties(app.rc PROPERTIES
  COMPILE_DEFINITIONS "FPVCAM_VERSION_COMMA=${FPVCAM_VERSION_COMMA};FPVCAM_VERSION_TEXT=\"${PROJECT_VERSION}\"")
target_link_libraries(FPVCam PRIVATE
  mfplat mf mfuuid mfsensorgroup setupapi shell32 comctl32 ole32 advapi32 gdi32 user32)
