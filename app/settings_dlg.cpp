// FPVCam: the settings window (the same choices as the tray menu, and the reception options).
// SPDX-License-Identifier: GPL-2.0-only
#include <windows.h>
#include <commctrl.h>

#include <algorithm>
#include <cmath>

#include "app.h"
#include "resource.h"

namespace fpvcam {
namespace {

bool g_filling = false;  // controls are being set by the program, not the user
bool g_dirty = false;

const std::vector<Channel> &table(int kind) {
  return kind == FPV_KIND_HDZERO ? g_app->radio.hdzero_channels() : g_app->radio.analog_channels();
}

int combo(HWND dlg, int id) { return static_cast<int>(SendDlgItemMessageW(dlg, id, CB_GETCURSEL, 0, 0)); }
void combo_add(HWND dlg, int id, const wchar_t *text) {
  SendDlgItemMessageW(dlg, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
}
void combo_set(HWND dlg, int id, int index) { SendDlgItemMessageW(dlg, id, CB_SETCURSEL, static_cast<WPARAM>(index), 0); }
bool checked(HWND dlg, int id) { return IsDlgButtonChecked(dlg, id) == BST_CHECKED; }

void set_dirty(HWND dlg, bool dirty) {
  g_dirty = dirty;
  EnableWindow(GetDlgItem(dlg, IDC_APPLY), dirty);
}

// The channel list of one system, with "Other frequency" last; selects the entry at mhz.
void fill_channels(HWND dlg, int kind, double mhz) {
  SendDlgItemMessageW(dlg, IDC_CHANNEL, CB_RESETCONTENT, 0, 0);
  const auto &list = table(kind);
  int select = static_cast<int>(list.size());
  for (size_t i = 0; i < list.size(); i++) {
    wchar_t text[48];
    swprintf_s(text, L"%s  -  %d MHz", widen(list[i].name).c_str(), list[i].mhz);
    combo_add(dlg, IDC_CHANNEL, text);
    if (std::fabs(list[i].mhz - mhz) < 0.5 && select == static_cast<int>(list.size())) select = static_cast<int>(i);
  }
  combo_add(dlg, IDC_CHANNEL, L"Other frequency");
  combo_set(dlg, IDC_CHANNEL, select);
}

void enable_gain(HWND dlg) {
  const BOOL fixed = !checked(dlg, IDC_GAIN_AUTO);
  EnableWindow(GetDlgItem(dlg, IDC_GAIN), fixed);
  EnableWindow(GetDlgItem(dlg, IDC_GAIN_LABEL), fixed);
  EnableWindow(GetDlgItem(dlg, IDC_GAIN_UNIT), fixed);
}

void fill(HWND dlg, const Config &c) {
  g_filling = true;
  combo_set(dlg, IDC_SYSTEM, c.kind == FPV_KIND_HDZERO ? 1 : 0);
  fill_channels(dlg, c.kind, c.mhz);
  SetDlgItemInt(dlg, IDC_MHZ, static_cast<UINT>(c.mhz + 0.5), FALSE);
  combo_set(dlg, IDC_SCAN_SYSTEMS, c.scan_systems == FPV_SYSTEMS_ANALOG ? 1 : c.scan_systems == FPV_SYSTEMS_HDZERO ? 2 : 0);
  combo_set(dlg, IDC_ANTENNAS, c.diversity);
  CheckDlgButton(dlg, IDC_GAIN_AUTO, c.gain_auto ? BST_CHECKED : BST_UNCHECKED);
  SetDlgItemInt(dlg, IDC_GAIN, static_cast<UINT>(c.gain_db + 0.5), FALSE);
  CheckDlgButton(dlg, IDC_COMB, c.comb ? BST_CHECKED : BST_UNCHECKED);
  CheckDlgButton(dlg, IDC_SCAN_START, c.scan_on_start ? BST_CHECKED : BST_UNCHECKED);
  CheckDlgButton(dlg, IDC_AUTOSTART, autostart_enabled() ? BST_CHECKED : BST_UNCHECKED);
  enable_gain(dlg);
  g_filling = false;
}

// What the controls say, on top of the settings they do not show. False (with a message) if a number is out of range.
bool read(HWND dlg, Config *out) {
  Config c = g_app->config;
  c.kind = combo(dlg, IDC_SYSTEM) == 1 ? FPV_KIND_HDZERO : FPV_KIND_ANALOG;
  BOOL ok = FALSE;
  const UINT mhz = GetDlgItemInt(dlg, IDC_MHZ, &ok, FALSE);
  if (!ok || mhz < 4900 || mhz > 6100) {
    MessageBoxW(dlg, L"The frequency must be between 4900 and 6100 MHz.", kAppName, MB_OK | MB_ICONWARNING);
    SetFocus(GetDlgItem(dlg, IDC_MHZ));
    return false;
  }
  c.mhz = mhz;
  c.gain_auto = checked(dlg, IDC_GAIN_AUTO);
  if (!c.gain_auto) {
    const UINT gain = GetDlgItemInt(dlg, IDC_GAIN, &ok, FALSE);
    if (!ok || gain > 49) {
      MessageBoxW(dlg, L"The fixed gain must be between 0 and 49 dB.", kAppName, MB_OK | MB_ICONWARNING);
      SetFocus(GetDlgItem(dlg, IDC_GAIN));
      return false;
    }
    c.gain_db = gain;
  }
  const int scan = combo(dlg, IDC_SCAN_SYSTEMS);
  c.scan_systems = scan == 1 ? FPV_SYSTEMS_ANALOG : scan == 2 ? FPV_SYSTEMS_HDZERO : FPV_SYSTEMS_BOTH;
  c.diversity = std::clamp(combo(dlg, IDC_ANTENNAS), 0, 2);
  c.comb = checked(dlg, IDC_COMB);
  c.scan_on_start = checked(dlg, IDC_SCAN_START);
  *out = c;
  return true;
}

bool apply(HWND dlg) {
  Config next;
  if (!read(dlg, &next)) return false;
  app_apply_config(next);
  if (checked(dlg, IDC_AUTOSTART) != autostart_enabled()) set_autostart(checked(dlg, IDC_AUTOSTART));
  set_dirty(dlg, false);
  return true;
}

void show_status(HWND dlg) {
  const RadioStatus s = g_app->radio.status();
  // the adapter and its driver
  std::wstring adapter;
  bool any_wifi = false, any_winusb = false;
  for (const Adapter &a : s.adapters) {
    if (!adapter.empty()) adapter += L"\n";
    adapter += a.name + L" (" + a.id_text() + L"): " +
               (a.winusb() ? std::wstring(s.usb3 ? L"WinUSB driver, USB 3" : L"WinUSB driver")
                           : a.service.empty() ? std::wstring(L"no driver")
                                               : L"Wi-Fi driver (" + a.service + L"), not usable by FPVCam yet");
    (a.winusb() ? any_winusb : any_wifi) = true;
  }
  if (adapter.empty()) adapter = L"No supported adapter is plugged in (RTL8812BU: TP-Link Archer T3U, T3U Plus, T4U v3 and alike).";
  SetDlgItemTextW(dlg, IDC_ADAPTER, adapter.c_str());
  // one button: the swap that applies (the WinUSB one first, as that is what FPVCam needs)
  const HWND button = GetDlgItem(dlg, IDC_DRIVER);
  SetWindowTextW(button, any_wifi || !any_winusb ? L"Switch to WinUSB driver..." : L"Restore Wi-Fi driver...");
  EnableWindow(button, (any_wifi || any_winusb) && !g_app->busy);
  SetWindowLongPtrW(button, GWLP_USERDATA, any_wifi || !any_winusb ? 1 : 0);

  std::wstring line = s.line();
  if (s.receiving()) {
    wchar_t more[64];
    swprintf_s(more, L", %.0f pictures a second, signal %d of 4", s.fps, std::clamp(s.bars, 0, 4));
    line += more;
  }
  if (s.usb_unstable && s.state == RadioState::Watching) line += L" (USB link unstable: try another USB 3 port)";
  SetDlgItemTextW(dlg, IDC_STATUS, line.c_str());
  SetDlgItemTextW(dlg, IDC_CAMERA,
                  !s.camera_ok ? (s.camera_error.empty() ? L"Camera: starting" : (L"Camera: " + s.camera_error).c_str())
                  : s.camera_in_use ? L"Camera \"FPVCam\": a program is using it"
                                    : L"Camera \"FPVCam\": ready. Pick it as the camera in any program.");
  SetDlgItemTextW(dlg, IDC_SCAN, s.state == RadioState::Scanning ? L"Stop scan" : L"Scan for signals");
}

INT_PTR CALLBACK dialog_proc(HWND dlg, UINT message, WPARAM wparam, LPARAM) {
  switch (message) {
    case WM_INITDIALOG: {
      const HICON big = static_cast<HICON>(LoadImageW(g_app->instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                                      GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED));
      const HICON little = static_cast<HICON>(LoadImageW(g_app->instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                                        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
      SendMessageW(dlg, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(big));
      SendMessageW(dlg, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(little));
      combo_add(dlg, IDC_SYSTEM, L"Analog");
      combo_add(dlg, IDC_SYSTEM, L"HDZero");
      combo_add(dlg, IDC_SCAN_SYSTEMS, L"Analog and HDZero");
      combo_add(dlg, IDC_SCAN_SYSTEMS, L"Analog only");
      combo_add(dlg, IDC_SCAN_SYSTEMS, L"HDZero only");
      combo_add(dlg, IDC_ANTENNAS, L"One antenna (A)");
      combo_add(dlg, IDC_ANTENNAS, L"Both combined (rides out fades, more processor use)");
      combo_add(dlg, IDC_ANTENNAS, L"The better of the two");
      SendDlgItemMessageW(dlg, IDC_MHZ, EM_SETLIMITTEXT, 4, 0);
      SendDlgItemMessageW(dlg, IDC_GAIN, EM_SETLIMITTEXT, 2, 0);
      fill(dlg, g_app->config);
      show_status(dlg);
      set_dirty(dlg, false);
      return TRUE;
    }
    case WM_COMMAND: {
      const UINT id = LOWORD(wparam), code = HIWORD(wparam);
      switch (id) {
        case IDOK:
          if (apply(dlg)) DestroyWindow(dlg);
          return TRUE;
        case IDCANCEL:
          DestroyWindow(dlg);
          return TRUE;
        case IDC_APPLY:
          apply(dlg);
          return TRUE;
        case IDC_DRIVER:
          app_change_driver(dlg, GetWindowLongPtrW(GetDlgItem(dlg, IDC_DRIVER), GWLP_USERDATA) != 0);
          return TRUE;
        case IDC_SCAN: {
          const RadioStatus s = g_app->radio.status();
          if (s.state == RadioState::Scanning) {
            g_app->radio.watch(g_app->config.mhz, g_app->config.kind);  // back to the channel
          } else {
            const int scan = combo(dlg, IDC_SCAN_SYSTEMS);
            g_app->radio.scan(scan == 1 ? FPV_SYSTEMS_ANALOG : scan == 2 ? FPV_SYSTEMS_HDZERO : FPV_SYSTEMS_BOTH);
          }
          return TRUE;
        }
        case IDC_SYSTEM:
          if (code == CBN_SELCHANGE && !g_filling) {
            // the same frequency in the other system's list, if it has it
            const UINT mhz = GetDlgItemInt(dlg, IDC_MHZ, nullptr, FALSE);
            g_filling = true;
            fill_channels(dlg, combo(dlg, IDC_SYSTEM) == 1 ? FPV_KIND_HDZERO : FPV_KIND_ANALOG, mhz);
            g_filling = false;
            set_dirty(dlg, true);
          }
          return TRUE;
        case IDC_CHANNEL:
          if (code == CBN_SELCHANGE && !g_filling) {
            const auto &list = table(combo(dlg, IDC_SYSTEM) == 1 ? FPV_KIND_HDZERO : FPV_KIND_ANALOG);
            const int i = combo(dlg, IDC_CHANNEL);
            g_filling = true;
            if (i >= 0 && i < static_cast<int>(list.size())) SetDlgItemInt(dlg, IDC_MHZ, static_cast<UINT>(list[static_cast<size_t>(i)].mhz), FALSE);
            else SetFocus(GetDlgItem(dlg, IDC_MHZ));
            g_filling = false;
            set_dirty(dlg, true);
          }
          return TRUE;
        case IDC_MHZ:
          if (code == EN_CHANGE && !g_filling) {
            // a frequency typed in: show its channel name, if it is one
            const UINT mhz = GetDlgItemInt(dlg, IDC_MHZ, nullptr, FALSE);
            const auto &list = table(combo(dlg, IDC_SYSTEM) == 1 ? FPV_KIND_HDZERO : FPV_KIND_ANALOG);
            int select = static_cast<int>(list.size());
            for (size_t i = 0; i < list.size(); i++)
              if (static_cast<UINT>(list[i].mhz) == mhz) {
                select = static_cast<int>(i);
                break;
              }
            combo_set(dlg, IDC_CHANNEL, select);
            set_dirty(dlg, true);
          }
          return TRUE;
        case IDC_GAIN_AUTO:
          enable_gain(dlg);
          set_dirty(dlg, true);
          return TRUE;
        case IDC_GAIN:
          if (code == EN_CHANGE && !g_filling) set_dirty(dlg, true);
          return TRUE;
        case IDC_ANTENNAS:
        case IDC_SCAN_SYSTEMS:
          if (code == CBN_SELCHANGE && !g_filling) set_dirty(dlg, true);
          return TRUE;
        case IDC_COMB:
        case IDC_SCAN_START:
        case IDC_AUTOSTART:
          set_dirty(dlg, true);
          return TRUE;
      }
      return FALSE;
    }
    case WM_CLOSE:
      DestroyWindow(dlg);
      return TRUE;
    case WM_DESTROY:
      g_app->settings = nullptr;
      return TRUE;
  }
  return FALSE;
}

}  // namespace

void show_settings() {
  App &app = *g_app;
  if (!app.settings) {
    app.settings = CreateDialogParamW(app.instance, MAKEINTRESOURCEW(IDD_SETTINGS), nullptr, dialog_proc, 0);
    if (!app.settings) return;
  }
  ShowWindow(app.settings, IsIconic(app.settings) ? SW_RESTORE : SW_SHOW);
  SetForegroundWindow(app.settings);
}

void settings_refresh() {
  App &app = *g_app;
  if (!app.settings) return;
  show_status(app.settings);
  // The channel can change behind the window (the tray menu, the end of a scan): follow it unless edits are pending.
  if (!g_dirty) fill(app.settings, app.config);
}

}  // namespace fpvcam
