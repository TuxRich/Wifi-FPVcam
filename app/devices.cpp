// SPDX-License-Identifier: GPL-2.0-only
#include "devices.h"

#include <initguid.h>
#include <devpkey.h>
#include <setupapi.h>
#include <shellapi.h>

#include <cwchar>

#include "../common/driver_codes.h"
#include "engine.h"

namespace fpvcam {
namespace {

std::wstring reg_property(HDEVINFO set, SP_DEVINFO_DATA &dev, DWORD property) {
  wchar_t buf[1024];
  DWORD type = 0, size = 0;
  if (!SetupDiGetDeviceRegistryPropertyW(set, &dev, property, &type, reinterpret_cast<BYTE *>(buf), sizeof buf - 2, &size))
    return {};
  if (type != REG_SZ && type != REG_MULTI_SZ) return {};
  buf[_countof(buf) - 1] = 0;
  return buf;  // (of a multi-string: the first)
}

std::wstring dev_property(HDEVINFO set, SP_DEVINFO_DATA &dev, const DEVPROPKEY &key) {
  wchar_t buf[1024];
  DEVPROPTYPE type = 0;
  DWORD size = 0;
  if (!SetupDiGetDevicePropertyW(set, &dev, &key, &type, reinterpret_cast<BYTE *>(buf), sizeof buf - 2, &size, 0)) return {};
  if (type != DEVPROP_TYPE_STRING) return {};
  buf[_countof(buf) - 1] = 0;
  return buf;
}

}  // namespace

std::wstring Adapter::id_text() const {
  wchar_t text[16];
  swprintf_s(text, L"%04X:%04X", vid, pid);
  return text;
}

std::vector<Adapter> list_adapters(const Engine &engine) {
  std::vector<Adapter> found;
  const HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
  if (set == INVALID_HANDLE_VALUE) return found;
  SP_DEVINFO_DATA dev{};
  dev.cbSize = sizeof dev;
  for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &dev); i++) {
    wchar_t id[512];
    if (!SetupDiGetDeviceInstanceIdW(set, &dev, id, _countof(id), nullptr)) continue;
    // USB\VID_xxxx&PID_xxxx\serial: the device itself. (USB\VID_..&PID_..&MI_nn\...: one interface of a
    // composite device, which these adapters are not once in Wi-Fi mode.)
    unsigned vid = 0, pid = 0;
    if (swscanf_s(id, L"USB\\VID_%4x&PID_%4x", &vid, &pid) != 2) continue;
    if (wcsstr(id, L"&MI_")) continue;
    if (!engine.is_supported(static_cast<uint16_t>(vid), static_cast<uint16_t>(pid))) continue;
    Adapter a;
    a.vid = static_cast<uint16_t>(vid);
    a.pid = static_cast<uint16_t>(pid);
    a.instance_id = id;
    a.name = reg_property(set, dev, SPDRP_FRIENDLYNAME);
    if (a.name.empty()) a.name = reg_property(set, dev, SPDRP_DEVICEDESC);
    if (a.name.empty()) a.name = L"Wi-Fi adapter";
    a.service = reg_property(set, dev, SPDRP_SERVICE);
    a.inf = dev_property(set, dev, DEVPKEY_Device_DriverInfPath);
    found.push_back(std::move(a));
  }
  SetupDiDestroyDeviceInfoList(set);
  return found;
}

int run_driver_helper(HWND owner, const Adapter &adapter, bool install, std::wstring *text) {
  const std::wstring exe = exe_dir() + L"\\FPVCamDriver.exe";
  wchar_t args[600];
  swprintf_s(args, L"%s --vid %04X --pid %04X --instance \"%s\"", install ? L"install" : L"restore", adapter.vid,
             adapter.pid, adapter.instance_id.c_str());
  SHELLEXECUTEINFOW run{};
  run.cbSize = sizeof run;
  run.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
  run.hwnd = owner;
  run.lpVerb = L"runas";  // the helper asks for administrator rights itself; this makes the prompt ours to wait on
  run.lpFile = exe.c_str();
  run.lpParameters = args;
  run.nShow = SW_HIDE;
  if (!ShellExecuteExW(&run) || !run.hProcess) {
    const DWORD err = GetLastError();
    if (err == ERROR_CANCELLED) {
      if (text) *text = L"Not changed: administrator rights were not given.";
      return -1;
    }
    if (text) *text = L"FPVCamDriver.exe could not be started (error " + std::to_wstring(err) + L").";
    return -2;
  }
  // Installing a driver takes up to a minute; keep this window's messages moving meanwhile.
  for (;;) {
    const DWORD r = MsgWaitForMultipleObjects(1, &run.hProcess, FALSE, INFINITE, QS_ALLINPUT);
    if (r != WAIT_OBJECT_0 + 1) break;
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }
  DWORD code = 1;
  GetExitCodeProcess(run.hProcess, &code);
  CloseHandle(run.hProcess);
  if (text) {
    if (code == kDriverOk)
      *text = install ? L"The adapter now uses the WinUSB driver." : L"The adapter's own driver is back.";
    else
      *text = std::wstring(driver_exit_text(static_cast<int>(code))) +
              (code == kDriverRebootNeeded || code == kDriverNotWinUsb || code == kDriverNoDevice
                   ? L""
                   : L"\n\nThe details are in FPVCamDriver.log, in the temporary folder (%TEMP%) of the account that "
                     L"gave administrator rights.");
  }
  return static_cast<int>(code);
}

}  // namespace fpvcam
