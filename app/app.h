// FPVCam: what the tray icon's window and the settings window share.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <windows.h>

#include "config.h"
#include "engine.h"
#include "radio_controller.h"
#include "video_out.h"

namespace fpvcam {

inline constexpr UINT kMsgTray = WM_APP + 1;      // from the notification icon
inline constexpr UINT kMsgStatus = WM_APP + 2;    // the radio's status changed
inline constexpr UINT kMsgSettings = WM_APP + 3;  // show the settings window (a second FPVCam was started)
inline constexpr UINT kMsgMenu = WM_APP + 4;      // show the icon's menu at the pointer (for tests)
inline constexpr wchar_t kWindowClass[] = L"FPVCamTrayWindow";
inline constexpr wchar_t kAppName[] = L"FPVCam";

struct App {
  HINSTANCE instance = nullptr;
  HWND window = nullptr;    // hidden; owns the notification icon
  HWND settings = nullptr;  // the settings window while it is open
  Engine engine;
  VideoOut video;
  RadioController radio{engine, video};
  Config config;
  bool busy = false;  // a driver change is running: no menus meanwhile
};

extern App *g_app;

// Saves `next` and hands it to the radio; tunes if the channel changed.
void app_apply_config(const Config &next);
// The Zadig step: put the WinUSB driver on the adapter (install) or take it off again. Asks first.
void app_change_driver(HWND owner, bool install);
bool autostart_enabled();
void set_autostart(bool on);

void show_settings();
void settings_refresh();  // the status changed while the settings window is open

}  // namespace fpvcam
