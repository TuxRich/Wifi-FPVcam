// FPVCam: the tray icon, its menu, and the program's start and end.
// SPDX-License-Identifier: GPL-2.0-only
#include <windows.h>
#include <commctrl.h>
#include <dbt.h>
#include <initguid.h>
#include <shellapi.h>
#include <usbiodef.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "../common/driver_codes.h"
#include "app.h"
#include "applog.h"
#include "resource.h"

namespace fpvcam {

App *g_app = nullptr;

namespace {

constexpr UINT kTrayId = 1;
constexpr UINT_PTR kTimerDevices = 1;
UINT g_taskbar_created = 0;
HICON g_icons[4];  // by dot: none, green, amber, red
int g_icon_shown = -1;
std::wstring g_tip_shown;
bool g_told_driver = false, g_told_camera = false;
RadioStatus g_status;  // as of the last status message

enum Dot { kNone, kGreen, kAmber, kRed };

// The program's icon at the notification area's size with a status dot in the corner.
HICON make_icon(HINSTANCE instance, Dot dot) {
  const int size = GetSystemMetrics(SM_CXSMICON);
  HICON base = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, size, size, 0));
  if (dot == kNone || !base) return base;
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = size;
  bi.bmiHeader.biHeight = -size;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  void *bits = nullptr;
  const HDC screen = GetDC(nullptr);
  const HDC dc = CreateCompatibleDC(screen);
  const HBITMAP colour = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  ReleaseDC(nullptr, screen);
  if (!colour || !bits) {
    DeleteDC(dc);
    return base;
  }
  const HGDIOBJ old = SelectObject(dc, colour);
  DrawIconEx(dc, 0, 0, base, size, size, 0, nullptr, DI_NORMAL);
  SelectObject(dc, old);
  DeleteDC(dc);
  GdiFlush();
  // The dot: a filled circle with a dark rim, drawn by hand so its edge is smooth (GDI's is not).
  const COLORREF fill = dot == kGreen ? RGB(52, 199, 89) : dot == kAmber ? RGB(255, 179, 0) : RGB(255, 69, 58);
  const double r = size * 0.27, cx = size - r - 0.5, cy = size - r - 0.5, rim = std::max(1.0, size / 16.0);
  auto *px = static_cast<uint32_t *>(bits);
  for (int y = 0; y < size; y++) {
    for (int x = 0; x < size; x++) {
      const double d = std::hypot(x + 0.5 - cx, y + 0.5 - cy);
      const double outer = std::clamp(r + rim - d + 0.5, 0.0, 1.0);  // coverage of rim and dot together
      const double inner = std::clamp(r - d + 0.5, 0.0, 1.0);        // of the dot
      if (outer <= 0) continue;
      uint32_t &p = px[y * size + x];
      const double a0 = (p >> 24) / 255.0;
      double red = ((p >> 16) & 255) / 255.0, green = ((p >> 8) & 255) / 255.0, blue = (p & 255) / 255.0;  // premultiplied
      // rim (dark) over the icon, then the dot over that
      const double rim_r = 0.07, rim_g = 0.08, rim_b = 0.10;
      red = red * (1 - outer) + rim_r * outer;
      green = green * (1 - outer) + rim_g * outer;
      blue = blue * (1 - outer) + rim_b * outer;
      double a = a0 * (1 - outer) + outer;
      red = red * (1 - inner) + GetRValue(fill) / 255.0 * inner;
      green = green * (1 - inner) + GetGValue(fill) / 255.0 * inner;
      blue = blue * (1 - inner) + GetBValue(fill) / 255.0 * inner;
      a = a * (1 - inner) + inner;
      const auto to8 = [](double v) { return static_cast<uint32_t>(std::clamp(v, 0.0, 1.0) * 255.0 + 0.5); };
      p = (to8(a) << 24) | (to8(red) << 16) | (to8(green) << 8) | to8(blue);
    }
  }
  ICONINFO info{};
  info.fIcon = TRUE;
  info.hbmColor = colour;
  info.hbmMask = CreateBitmap(size, size, 1, 1, nullptr);
  const HICON made = CreateIconIndirect(&info);
  DeleteObject(info.hbmMask);
  DeleteObject(colour);
  if (!made) return base;
  DestroyIcon(base);
  return made;
}

Dot dot_for(const RadioStatus &s) {
  switch (s.state) {
    case RadioState::Watching: return s.locked ? kGreen : kAmber;
    case RadioState::Scanning:
    case RadioState::Usb3:
    case RadioState::Opening:
    case RadioState::Starting:
    case RadioState::Released: return kAmber;
    case RadioState::Idle: return kNone;
    default: return kRed;
  }
}

std::wstring signal_text(const RadioStatus &s) {
  if (!s.receiving()) return {};
  wchar_t text[64];
  swprintf_s(text, L"%.0f pictures a second, signal %d of 4", s.fps, std::clamp(s.bars, 0, 4));
  return text;
}

std::wstring tip_for(const RadioStatus &s) {
  std::wstring tip = std::wstring(kAppName) + L"\n" + s.line();
  const std::wstring signal = signal_text(s);
  if (!signal.empty()) tip += L"\n" + signal;
  if (!s.camera_ok && !s.camera_error.empty()) tip += L"\nCamera: not available";
  else if (s.camera_in_use) tip += L"\nCamera in use";
  if (tip.size() > 127) tip.resize(127);  // what a tooltip holds
  return tip;
}

void tray_add(HWND window) {
  NOTIFYICONDATAW n{};
  n.cbSize = sizeof n;
  n.hWnd = window;
  n.uID = kTrayId;
  n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
  n.uCallbackMessage = kMsgTray;
  n.hIcon = g_icons[g_icon_shown < 0 ? kAmber : g_icon_shown];
  wcsncpy_s(n.szTip, g_tip_shown.empty() ? kAppName : g_tip_shown.c_str(), _TRUNCATE);
  Shell_NotifyIconW(NIM_ADD, &n);
  n.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &n);
}

void tray_update(HWND window, const RadioStatus &s) {
  const int icon = dot_for(s);
  const std::wstring tip = tip_for(s);
  if (icon == g_icon_shown && tip == g_tip_shown) return;
  g_icon_shown = icon;
  g_tip_shown = tip;
  NOTIFYICONDATAW n{};
  n.cbSize = sizeof n;
  n.hWnd = window;
  n.uID = kTrayId;
  n.uFlags = NIF_ICON | NIF_TIP | NIF_SHOWTIP;
  n.hIcon = g_icons[icon];
  wcsncpy_s(n.szTip, tip.c_str(), _TRUNCATE);
  Shell_NotifyIconW(NIM_MODIFY, &n);
}

void tray_tell(HWND window, const wchar_t *title, const wchar_t *text) {
  NOTIFYICONDATAW n{};
  n.cbSize = sizeof n;
  n.hWnd = window;
  n.uID = kTrayId;
  n.uFlags = NIF_INFO | NIF_SHOWTIP;
  n.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
  wcsncpy_s(n.szInfoTitle, title, _TRUNCATE);
  wcsncpy_s(n.szInfo, text, _TRUNCATE);
  Shell_NotifyIconW(NIM_MODIFY, &n);
}

std::wstring channel_label(const Channel &c) {
  wchar_t text[48];
  swprintf_s(text, L"%s\t%d MHz", widen(c.name).c_str(), c.mhz);
  return text;
}

const wchar_t *band_name(char letter) {
  switch (letter) {
    case 'A': return L"Band A";
    case 'B': return L"Band B";
    case 'E': return L"Band E";
    case 'F': return L"Band F (Fatshark)";
    case 'R': return L"Raceband";
    case 'L': return L"Lowband";
    default: return L"Other";
  }
}

void show_menu(HWND window) {
  App &app = *g_app;
  const RadioStatus s = app.radio.status();
  const bool watching = s.state == RadioState::Watching;
  const bool open = watching || s.state == RadioState::Scanning || s.state == RadioState::Idle;
  const auto current = [&](int kind, int mhz) {
    // the channel being watched, or the one that will be once an adapter is there
    const double now_mhz = watching ? s.mhz : app.config.mhz;
    const int now_kind = watching ? s.kind : app.config.kind;
    return now_kind == kind && std::fabs(now_mhz - mhz) < 0.5;
  };

  const HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING | MF_DISABLED, 0, s.line().c_str());
  const std::wstring signal = signal_text(s);
  if (!signal.empty()) AppendMenuW(menu, MF_STRING | MF_DISABLED, 0, signal.c_str());
  if (!s.camera_ok && !s.camera_error.empty())
    AppendMenuW(menu, MF_STRING | MF_DISABLED, 0, (L"Camera: " + s.camera_error).c_str());
  else if (s.camera_ok)
    AppendMenuW(menu, MF_STRING | MF_DISABLED, 0,
                s.camera_in_use ? L"Camera \"FPVCam\": in use" : L"Camera \"FPVCam\": ready, not in use");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

  AppendMenuW(menu, MF_STRING | (s.state == RadioState::Scanning ? MF_CHECKED : 0), IDM_SCAN, L"Scan for signals");
  const HMENU found = CreatePopupMenu();
  if (s.found.empty()) {
    AppendMenuW(found, MF_STRING | MF_DISABLED, 0, L"(none yet: run a scan)");
  } else {
    for (size_t i = 0; i < s.found.size() && i < 100; i++) {
      const FoundSignal &f = s.found[i];
      wchar_t text[96];
      swprintf_s(text, L"%s%s%.0f MHz  %s%s%s\tsignal %d of 4", widen(f.name).c_str(), f.name.empty() ? L"" : L"  ",
                 f.mhz, f.kind == FPV_KIND_HDZERO ? L"HDZero" : L"analog", f.std_name.empty() ? L"" : L" ",
                 widen(f.std_name).c_str(), std::clamp(f.bars, 0, 4));
      const bool on = watching && s.kind == f.kind && std::fabs(s.mhz - f.mhz) < 0.5;
      AppendMenuW(found, MF_STRING | (on ? MF_CHECKED : 0), IDM_FOUND_BASE + static_cast<UINT>(i), text);
    }
  }
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(found), L"Found signals");

  // Analog: a submenu a band, by the channel names' letter.
  const HMENU analog = CreatePopupMenu();
  const auto &at = app.radio.analog_channels();
  for (size_t i = 0; i < at.size();) {
    const char letter = at[i].name.empty() ? '?' : at[i].name[0];
    const HMENU band = CreatePopupMenu();
    bool band_on = false;
    for (; i < at.size() && (at[i].name.empty() ? '?' : at[i].name[0]) == letter; i++) {
      const bool on = current(FPV_KIND_ANALOG, at[i].mhz);
      band_on |= on;
      AppendMenuW(band, MF_STRING | (on ? MF_CHECKED : 0), IDM_ANALOG_BASE + static_cast<UINT>(i),
                  channel_label(at[i]).c_str());
    }
    AppendMenuW(analog, MF_POPUP | (band_on ? MF_CHECKED : 0), reinterpret_cast<UINT_PTR>(band), band_name(letter));
  }
  const bool analog_on = (watching ? s.kind : app.config.kind) == FPV_KIND_ANALOG;
  AppendMenuW(menu, MF_POPUP | (analog_on ? MF_CHECKED : 0), reinterpret_cast<UINT_PTR>(analog), L"Analog");

  const HMENU hdzero = CreatePopupMenu();
  const auto &ht = app.radio.hdzero_channels();
  for (size_t i = 0; i < ht.size(); i++)
    AppendMenuW(hdzero, MF_STRING | (current(FPV_KIND_HDZERO, ht[i].mhz) ? MF_CHECKED : 0),
                IDM_HDZERO_BASE + static_cast<UINT>(i), channel_label(ht[i]).c_str());
  AppendMenuW(menu, MF_POPUP | (!analog_on ? MF_CHECKED : 0), reinterpret_cast<UINT_PTR>(hdzero), L"HDZero");

  AppendMenuW(menu, MF_STRING | (open && s.state != RadioState::Idle ? 0 : MF_GRAYED), IDM_STOP, L"Stop receiving");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

  const HMENU adapter = CreatePopupMenu();
  bool any_wifi = false, any_winusb = false;
  if (s.adapters.empty()) AppendMenuW(adapter, MF_STRING | MF_DISABLED, 0, L"(no supported adapter plugged in)");
  for (const Adapter &a : s.adapters) {
    const std::wstring text = a.name + L" (" + a.id_text() + L"): " +
                              (a.winusb() ? L"WinUSB driver, ready for FPVCam"
                                          : a.service.empty() ? L"no driver" : L"Wi-Fi driver (" + a.service + L")");
    AppendMenuW(adapter, MF_STRING | MF_DISABLED, 0, text.c_str());
    (a.winusb() ? any_winusb : any_wifi) = true;
  }
  AppendMenuW(adapter, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(adapter, MF_STRING | (any_wifi ? 0 : MF_GRAYED), IDM_DRIVER_INSTALL, L"Switch to WinUSB driver...");
  AppendMenuW(adapter, MF_STRING | (any_winusb ? 0 : MF_GRAYED), IDM_DRIVER_RESTORE, L"Restore Wi-Fi driver...");
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(adapter), L"Adapter");

  AppendMenuW(menu, MF_STRING, IDM_SETTINGS, L"Settings...");
  AppendMenuW(menu, MF_STRING | (autostart_enabled() ? MF_CHECKED : 0), IDM_AUTOSTART, L"Start with Windows");
  AppendMenuW(menu, MF_STRING, IDM_LOG, L"Open log file");
  AppendMenuW(menu, MF_STRING, IDM_ABOUT, L"About FPVCam");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, IDM_EXIT, L"Exit");
  SetMenuDefaultItem(menu, IDM_SETTINGS, FALSE);

  g_status = s;  // the ids chosen refer to this snapshot
  POINT at_cursor;
  GetCursorPos(&at_cursor);
  SetForegroundWindow(window);  // or the menu stays up when clicked away from
  const UINT flags = TPM_RIGHTBUTTON | (GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN);
  TrackPopupMenuEx(menu, flags, at_cursor.x, at_cursor.y, window, nullptr);
  PostMessageW(window, WM_NULL, 0, 0);
  DestroyMenu(menu);  // (the submenus with it)
}

void watch_channel(double mhz, int kind) {
  App &app = *g_app;
  app.config.mhz = mhz;
  app.config.kind = kind;
  app.config.save();
  app.radio.watch(mhz, kind);
  if (app.settings) settings_refresh();
}

void show_about(HWND owner) {
  const wchar_t *text =
      L"FPVCam " FPVCAM_VERSION_WTEXT
      L"\n\nReceives analog and HDZero FPV video with an RTL8812BU Wi-Fi adapter and shows it to Windows as the "
      L"camera \"FPVCam\".\n\n"
      L"The radio and the video decoders are kepyur, wifi-sdr and devourer; the driver change uses libwdi. "
      L"FPVCam is free software under the GNU General Public License, version 2. It comes with no warranty.\n\n"
      L"Receive only signals you are allowed to.";
  MessageBoxW(owner, text, L"About FPVCam", MB_OK | MB_ICONINFORMATION);
}

void on_command(HWND window, UINT id) {
  App &app = *g_app;
  if (app.busy) return;
  if (id >= IDM_FOUND_BASE && id < IDM_FOUND_BASE + 100) {
    const size_t i = id - IDM_FOUND_BASE;
    if (i < g_status.found.size()) watch_channel(g_status.found[i].mhz, g_status.found[i].kind);
    return;
  }
  if (id >= IDM_ANALOG_BASE && id < IDM_ANALOG_BASE + 500) {
    const size_t i = id - IDM_ANALOG_BASE;
    if (i < app.radio.analog_channels().size()) watch_channel(app.radio.analog_channels()[i].mhz, FPV_KIND_ANALOG);
    return;
  }
  if (id >= IDM_HDZERO_BASE && id < IDM_HDZERO_BASE + 500) {
    const size_t i = id - IDM_HDZERO_BASE;
    if (i < app.radio.hdzero_channels().size()) watch_channel(app.radio.hdzero_channels()[i].mhz, FPV_KIND_HDZERO);
    return;
  }
  switch (id) {
    case IDM_SCAN: app.radio.scan(app.config.scan_systems); break;
    case IDM_STOP: app.radio.idle(); break;
    case IDM_SETTINGS: show_settings(); break;
    case IDM_AUTOSTART:
      set_autostart(!autostart_enabled());
      if (app.settings) settings_refresh();
      break;
    case IDM_LOG: ShellExecuteW(window, L"open", L"notepad.exe", (L"\"" + log_path() + L"\"").c_str(), nullptr, SW_SHOWNORMAL); break;
    case IDM_ABOUT: show_about(app.settings ? app.settings : window); break;
    case IDM_DRIVER_INSTALL: app_change_driver(app.settings ? app.settings : window, true); break;
    case IDM_DRIVER_RESTORE: app_change_driver(app.settings ? app.settings : window, false); break;
    case IDM_EXIT: DestroyWindow(window); break;
  }
}

void on_status(HWND window) {
  App &app = *g_app;
  const RadioStatus s = app.radio.status();
  tray_update(window, s);
  // A scan ends on the channel it found: that is the channel to come back to next time.
  if (s.state == RadioState::Watching && g_status.state == RadioState::Scanning &&
      (std::fabs(s.mhz - app.config.mhz) >= 0.5 || s.kind != app.config.kind)) {
    app.config.mhz = s.mhz;
    app.config.kind = s.kind;
    app.config.save();
  }
  if (s.state == RadioState::NeedsDriver && !g_told_driver && !app.settings) {
    g_told_driver = true;
    tray_tell(window, L"The adapter needs the WinUSB driver",
              L"Right-click the FPVCam icon and choose Adapter > Switch to WinUSB driver.");
  }
  if (!s.camera_ok && !s.camera_error.empty() && !g_told_camera) {
    g_told_camera = true;
    tray_tell(window, L"The FPVCam camera is not available", s.camera_error.c_str());
  }
  g_status = s;
  if (app.settings) settings_refresh();
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
  App &app = *g_app;
  switch (message) {
    case WM_CREATE: {
      DEV_BROADCAST_DEVICEINTERFACE_W filter{};
      filter.dbcc_size = sizeof filter;
      filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
      filter.dbcc_classguid = GUID_DEVINTERFACE_USB_DEVICE;
      RegisterDeviceNotificationW(window, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
      return 0;
    }
    case kMsgTray:
      if (app.busy) return 0;
      switch (LOWORD(lparam)) {
        case WM_CONTEXTMENU:
        case WM_RBUTTONUP: show_menu(window); break;
        case NIN_SELECT:
        case NIN_KEYSELECT:
        case WM_LBUTTONDBLCLK: show_settings(); break;
      }
      return 0;
    case kMsgStatus: on_status(window); return 0;
    case kMsgSettings: show_settings(); return 0;
    case kMsgMenu:
      if (!app.busy) show_menu(window);
      return 0;
    case WM_COMMAND: on_command(window, LOWORD(wparam)); return 0;
    case WM_DEVICECHANGE:
      // Plugs and unplugs come in bursts (and twice for the adapter's switch to USB 3): one look, a moment later.
      if (wparam == DBT_DEVICEARRIVAL || wparam == DBT_DEVICEREMOVECOMPLETE || wparam == DBT_DEVNODES_CHANGED)
        SetTimer(window, kTimerDevices, 400, nullptr);
      return TRUE;
    case WM_TIMER:
      if (wparam == kTimerDevices) {
        KillTimer(window, kTimerDevices);
        app.radio.devices_changed();
      }
      return 0;
    case WM_DPICHANGED:
    case WM_SETTINGCHANGE:
      return DefWindowProcW(window, message, wparam, lparam);
    case WM_ENDSESSION:
      if (wparam) DestroyWindow(window);
      return 0;
    case WM_DESTROY: {
      if (app.settings) DestroyWindow(app.settings);
      NOTIFYICONDATAW n{};
      n.cbSize = sizeof n;
      n.hWnd = window;
      n.uID = kTrayId;
      Shell_NotifyIconW(NIM_DELETE, &n);
      PostQuitMessage(0);
      return 0;
    }
    default:
      if (message == g_taskbar_created && g_taskbar_created) {  // Explorer restarted: the icon is gone
        tray_add(window);
        return 0;
      }
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

std::wstring exe_path() {
  wchar_t path[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
  return std::wstring(path, n);
}

}  // namespace

bool autostart_enabled() {
  wchar_t value[MAX_PATH + 32];
  DWORD size = sizeof value;
  if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kAppName, RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS)
    return false;
  return _wcsnicmp(value + 1, exe_path().c_str(), exe_path().size()) == 0;  // (after the opening quote)
}

void set_autostart(bool on) {
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return;
  if (on) {
    const std::wstring command = L"\"" + exe_path() + L"\" --tray";
    RegSetValueExW(key, kAppName, 0, REG_SZ, reinterpret_cast<const BYTE *>(command.c_str()),
                   static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
  } else {
    RegDeleteValueW(key, kAppName);
  }
  RegCloseKey(key);
}

void app_apply_config(const Config &next) {
  App &app = *g_app;
  const bool channel = std::fabs(next.mhz - app.config.mhz) >= 0.5 || next.kind != app.config.kind;
  app.config = next;
  app.config.save();
  app.radio.apply(app.config);
  if (channel) app.radio.watch(app.config.mhz, app.config.kind);
}

void app_change_driver(HWND owner, bool install) {
  App &app = *g_app;
  if (app.busy) return;
  const RadioStatus s = app.radio.status();
  const Adapter *target = nullptr;
  for (const Adapter &a : s.adapters)
    if (a.winusb() != install && !target) target = &a;
  if (!target) {
    MessageBoxW(owner,
                install ? L"There is no adapter that needs the WinUSB driver."
                        : L"There is no adapter on the WinUSB driver.",
                kAppName, MB_OK | MB_ICONINFORMATION);
    return;
  }
  const std::wstring what = target->name + L" (" + target->id_text() + L")";
  const std::wstring ask =
      install ? L"Put the WinUSB driver on this adapter?\n\n" + what +
                    L"\n\nFPVCam needs it to use the adapter as a video receiver. The adapter then no longer works as "
                    L"a Wi-Fi adapter on this PC until you choose Adapter > Restore Wi-Fi driver.\n\n"
                    L"Windows will ask for administrator rights. This takes up to a minute."
              : L"Take the WinUSB driver off this adapter?\n\n" + what +
                    L"\n\nWindows then uses the adapter's Wi-Fi driver again if it has one, and FPVCam can no longer "
                    L"use the adapter.\n\nWindows will ask for administrator rights.";
  if (MessageBoxW(owner, ask.c_str(), kAppName, MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;

  app.busy = true;
  if (app.settings) EnableWindow(app.settings, FALSE);
  const HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
  app.radio.release();  // the adapter must be closed while its driver changes
  logf(L"driver: %s for %s", install ? L"install WinUSB" : L"restore", target->instance_id.c_str());
  std::wstring text;
  const int code = run_driver_helper(owner, *target, install, &text);
  logf(L"driver: helper returned %d: %s", code, text.c_str());
  app.radio.resume();
  SetCursor(old);
  if (app.settings) EnableWindow(app.settings, TRUE);
  app.busy = false;
  g_told_driver = true;
  const bool fine = code == kDriverOk || code == kDriverRebootNeeded;
  MessageBoxW(owner, text.c_str(), kAppName, MB_OK | (fine ? MB_ICONINFORMATION : MB_ICONWARNING));
}

}  // namespace fpvcam

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
  using namespace fpvcam;
  // One FPVCam a session: a second start shows the first one's settings window.
  const HANDLE once = CreateMutexW(nullptr, FALSE, L"Local\\FPVCam.Running");
  if (once && GetLastError() == ERROR_ALREADY_EXISTS) {
    if (const HWND first = FindWindowW(kWindowClass, nullptr)) PostMessageW(first, kMsgSettings, 0, 0);
    return 0;
  }
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  INITCOMMONCONTROLSEX controls{sizeof controls, ICC_STANDARD_CLASSES | ICC_UPDOWN_CLASS};
  InitCommonControlsEx(&controls);

  static App app;  // (static: big, and the window procedure reaches it through g_app)
  g_app = &app;
  app.instance = instance;
  log_open();
  logf(L"FPVCam %s starting", FPVCAM_VERSION_WTEXT);
  const bool first_run = !app.config.load();

  if (!app.engine.load()) {
    log_text(app.engine.error());
    MessageBoxW(nullptr, (L"FPVCam cannot start.\n\n" + app.engine.error()).c_str(), kAppName, MB_OK | MB_ICONERROR);
    return 1;
  }

  for (int i = 0; i < 4; i++) g_icons[i] = make_icon(instance, static_cast<Dot>(i));
  g_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = window_proc;
  wc.hInstance = instance;
  wc.lpszClassName = kWindowClass;
  wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP));
  RegisterClassExW(&wc);
  app.window = CreateWindowExW(0, kWindowClass, kAppName, WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
  if (!app.window) return 1;
  tray_add(app.window);

  app.video.start();
  app.radio.start(app.window, kMsgStatus, app.config);
  if (first_run) {
    app.config.save();
    tray_tell(app.window, L"FPVCam is running",
              L"It lives here in the notification area: right-click its icon for channels and settings.");
  }

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    if (app.settings && IsDialogMessageW(app.settings, &msg)) continue;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }

  log_text("FPVCam exiting");
  app.radio.stop();  // closes the adapter and removes the camera
  app.video.stop();
  for (HICON icon : g_icons)
    if (icon) DestroyIcon(icon);
  log_close();
  CoUninitialize();
  if (once) CloseHandle(once);
  return 0;
}
