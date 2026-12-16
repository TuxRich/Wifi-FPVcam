// FPVCam: exit codes of FPVCamDriver.exe, the elevated helper that changes an adapter's driver. The tray app starts
// it and has nothing else to go by: an elevated program should not write where an unelevated one tells it to.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace fpvcam {

enum DriverExit : int {
  kDriverOk = 0,
  kDriverBadArgs = 2,
  kDriverNotElevated = 3,
  kDriverNoDevice = 4,       // the adapter named is not plugged in
  kDriverNotSupported = 5,   // not one of the USB ids FPVCam can use
  kDriverPrepareFailed = 6,  // the driver package could not be made (files, certificate)
  kDriverInstallFailed = 7,  // Windows refused to install it
  kDriverNotWinUsb = 8,      // restore: the adapter is not on a WinUSB driver FPVCam (or Zadig) installed
  kDriverRemoveFailed = 9,   // restore: Windows refused to remove the driver package
  kDriverRebootNeeded = 10,  // done, but Windows wants a restart before it takes effect
};

inline const wchar_t *driver_exit_text(int code) {
  switch (code) {
    case kDriverOk: return L"Done.";
    case kDriverBadArgs: return L"The driver helper was started with arguments it does not understand.";
    case kDriverNotElevated: return L"The driver helper did not get administrator rights.";
    case kDriverNoDevice: return L"The adapter is not plugged in any more.";
    case kDriverNotSupported: return L"This device is not an adapter FPVCam can use.";
    case kDriverPrepareFailed: return L"The WinUSB driver package could not be prepared.";
    case kDriverInstallFailed: return L"Windows did not install the WinUSB driver.";
    case kDriverNotWinUsb: return L"The adapter is not using a WinUSB driver that can be removed.";
    case kDriverRemoveFailed: return L"Windows did not remove the WinUSB driver.";
    case kDriverRebootNeeded: return L"Done. Windows asks for a restart before the change takes effect.";
    default: return L"The driver helper failed.";
  }
}

}  // namespace fpvcam
