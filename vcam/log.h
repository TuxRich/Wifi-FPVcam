// FPVCam virtual camera source: logging.
//
// The source is loaded by Windows services (Frame Server as Local Service, Frame Server Monitor as Local System)
// and by the programs that create or open the camera, so there is no console. Lines always go to
// OutputDebugString; with the registry value HKLM\Software\FPVCam\SourceLog (DWORD) set to 1 they also go to
// FPVCamSource.log in the temp folder of whichever account the process runs as (for Local Service:
// C:\Windows\ServiceProfiles\LocalService\AppData\Local\Temp). So does FPVCAM_SOURCE_LOG set in the environment
// of a program that loads the DLL itself.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <windows.h>

namespace fpvcam {

void log_line(const wchar_t *fmt, ...);
void log_hr(const char *function, int line, HRESULT hr);

}  // namespace fpvcam
