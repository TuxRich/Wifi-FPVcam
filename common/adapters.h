// FPVCam: the USB ids of the adapters it can use (RTL8812BU: Realtek's own id and the TP-Link ones).
//
// The radio engine has the same list (wifi-sdr's session.h: kUsbAliases and 0bda:b812) and is what the tray app
// asks; this copy is for the driver helper, which runs elevated and loads as little as it can. The tray app
// logs a line at start if the two ever differ.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>

namespace fpvcam {

struct UsbId {
  uint16_t vid, pid;
  const wchar_t *name;
};

inline constexpr UsbId kSupportedAdapters[] = {
    {0x0BDA, 0xB812, L"Realtek RTL8812BU"},
    {0x2357, 0x0115, L"TP-Link Archer T4U v3"},
    {0x2357, 0x012D, L"TP-Link Archer T3U"},
    {0x2357, 0x0138, L"TP-Link Archer T3U Plus"},
};

inline bool is_supported_adapter(uint16_t vid, uint16_t pid) {
  for (const UsbId &id : kSupportedAdapters)
    if (id.vid == vid && id.pid == pid) return true;
  return false;
}

}  // namespace fpvcam
