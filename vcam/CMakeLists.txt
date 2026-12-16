# FPVCamSource.dll: the virtual camera's media source (a COM in-process server).
# SPDX-License-Identifier: GPL-2.0-only
add_library(FPVCamSource SHARED
  dllmain.cpp
  log.cpp
  media_source.cpp
  media_stream.cpp
  FPVCamSource.def)
target_precompile_headers(FPVCamSource PRIVATE pch.h)
# WindowsApp: what C++/WinRT (winrt/base.h) links against
target_link_libraries(FPVCamSource PRIVATE WindowsApp mfplat mf mfuuid mfsensorgroup winmm ole32 advapi32 gdi32 user32)
