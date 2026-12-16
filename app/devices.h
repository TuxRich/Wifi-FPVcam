// FPVCam: the supported Wi-Fi adapters Windows has, and which driver each is on.
//
// The engine talks to the adapter through libusb, which needs Windows' generic WinUSB driver on it. A new adapter
// comes with its Wi-Fi driver (or none): FPVCamDriver.exe swaps it (driver/), which is what Zadig is used for.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace fpvcam {

class Engine;

struct Adapter {
  uint16_t vid = 0, pid = 0;
  std::wstring instance_id;  // USB\VID_0BDA&PID_B812\123456
  std::wstring name;         // what Device Manager shows
  std::wstring service;      // the driver's service: "WINUSB", "rtwlanu", ... or empty (no driver)
  std::wstring inf;          // the driver package in use: oem12.inf
  bool winusb() const { return _wcsicmp(service.c_str(), L"WINUSB") == 0; }
  std::wstring id_text() const;  // "0BDA:B812"
};

// Adapters that are plugged in now. Needs the engine only to ask which USB ids it supports.
std::vector<Adapter> list_adapters(const Engine &engine);

// Runs FPVCamDriver.exe elevated (Windows asks the user) and waits for it. install: put WinUSB on the adapter;
// else: take it off again, so the Wi-Fi driver comes back. Returns the helper's exit code (common/driver_codes.h;
// 0: done), -1 when the user said no, -2 when the helper could not be started; text gets a line for the user
// either way.
int run_driver_helper(HWND owner, const Adapter &adapter, bool install, std::wstring *text);

}  // namespace fpvcam
