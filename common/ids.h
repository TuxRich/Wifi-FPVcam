// FPVCam: names shared by the tray app, the camera DLL and the installer.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <guiddef.h>

namespace fpvcam {

// The virtual camera's media source (vcam/), registered under HKLM\Software\Classes\CLSID.
// {2A2A12DC-2AC9-4B3F-9DE2-9BDDFC97582A}
inline constexpr GUID kSourceClsid = {0x2a2a12dc, 0x2ac9, 0x4b3f, {0x9d, 0xe2, 0x9b, 0xdd, 0xfc, 0x97, 0x58, 0x2a}};
inline constexpr wchar_t kSourceClsidText[] = L"{2A2A12DC-2AC9-4B3F-9DE2-9BDDFC97582A}";

// The camera's name in Windows.
inline constexpr wchar_t kCameraName[] = L"FPVCam";

}  // namespace fpvcam
