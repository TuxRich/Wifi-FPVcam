// FPVCam: fpvcam_engine.dll, loaded at run time.
//
// The engine is built with another compiler (GCC), so there is no import library to link: its C functions
// (engine/fpvcam_engine.h) are looked up by name.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <windows.h>

#include <string>

#include "../engine/fpvcam_engine.h"

namespace fpvcam {

class Engine {
 public:
  // Loads the DLL from the program's folder. False: error() says why.
  bool load();
  bool loaded() const { return module_ != nullptr; }
  const std::wstring &error() const { return error_; }

  int init(fpv_frame_fn on_frame, fpv_log_fn on_log, void *user) { return init_(on_frame, on_log, user); }
  void shutdown() {
    if (shutdown_) shutdown_();
  }
  bool is_supported(uint16_t vid, uint16_t pid) const { return is_supported_ && is_supported_(vid, pid) != 0; }
  int find_adapter(fpv_adapter *out) { return find_adapter_(out); }
  int request_usb3(std::string *text);
  int open() { return open_(); }
  void close() { close_(); }
  bool is_open() { return is_open_() != 0; }
  int scan(int systems, double prefer_hz, int prefer_kind) { return scan_(systems, prefer_hz, prefer_kind); }
  int stop_scan() { return stop_scan_(); }
  int watch(double hz, int kind) { return watch_(hz, kind); }
  int idle() { return idle_(); }
  void set_gain(double db) { set_gain_(db); }
  void set_diversity(int d) { set_diversity_(d); }
  void set_comb(bool on) { set_comb_(on ? 1 : 0); }
  void set_log_debug(bool on) { set_log_debug_(on ? 1 : 0); }
  std::string last_error() { return text(last_error_); }
  std::string status_json() { return text(status_json_); }
  std::string pilots_json() { return text(pilots_json_); }
  std::string channels_json() { return text(channels_json_); }

 private:
  using TextFn = int(FPV_CALL *)(char *, int);
  static std::string text(TextFn fn);

  HMODULE module_ = nullptr;
  std::wstring error_;
  int(FPV_CALL *api_version_)(void) = nullptr;
  int(FPV_CALL *init_)(fpv_frame_fn, fpv_log_fn, void *) = nullptr;
  void(FPV_CALL *shutdown_)(void) = nullptr;
  void(FPV_CALL *set_log_debug_)(int) = nullptr;
  int(FPV_CALL *is_supported_)(uint16_t, uint16_t) = nullptr;
  int(FPV_CALL *find_adapter_)(fpv_adapter *) = nullptr;
  int(FPV_CALL *open_)(void) = nullptr;
  void(FPV_CALL *close_)(void) = nullptr;
  int(FPV_CALL *is_open_)(void) = nullptr;
  int(FPV_CALL *scan_)(int, double, int) = nullptr;
  int(FPV_CALL *stop_scan_)(void) = nullptr;
  int(FPV_CALL *watch_)(double, int) = nullptr;
  int(FPV_CALL *idle_)(void) = nullptr;
  void(FPV_CALL *set_gain_)(double) = nullptr;
  void(FPV_CALL *set_diversity_)(int) = nullptr;
  void(FPV_CALL *set_comb_)(int) = nullptr;
  TextFn request_usb3_ = nullptr, last_error_ = nullptr, status_json_ = nullptr, pilots_json_ = nullptr,
         channels_json_ = nullptr;
};

std::wstring widen(const std::string &utf8);
std::string narrow(const std::wstring &wide);
std::wstring exe_dir();  // the folder the program is in, no trailing backslash

}  // namespace fpvcam
