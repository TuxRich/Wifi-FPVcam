// SPDX-License-Identifier: GPL-2.0-only
#include "engine.h"

namespace fpvcam {

std::wstring widen(const std::string &utf8) {
  if (utf8.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
  return out;
}

std::string narrow(const std::wstring &wide) {
  if (wide.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr);
  return out;
}

std::wstring exe_dir() {
  wchar_t path[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
  std::wstring dir(path, n);
  const size_t slash = dir.find_last_of(L"\\/");
  return slash == std::wstring::npos ? L"." : dir.substr(0, slash);
}

bool Engine::load() {
  if (module_) return true;
  const std::wstring path = exe_dir() + L"\\fpvcam_engine.dll";
  module_ = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
  if (!module_) {
    error_ = L"fpvcam_engine.dll could not be loaded (error " + std::to_wstring(GetLastError()) + L") from " + path;
    return false;
  }
  bool all = true;
  const auto get = [&](const char *name, auto &fn) {
    fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(module_, name));
    if (!fn) {
      all = false;
      error_ = L"fpvcam_engine.dll has no function " + widen(name);
    }
  };
  get("fpv_api_version", api_version_);
  get("fpv_init", init_);
  get("fpv_shutdown", shutdown_);
  get("fpv_set_log_debug", set_log_debug_);
  get("fpv_is_supported", is_supported_);
  get("fpv_find_adapter", find_adapter_);
  get("fpv_request_usb3", request_usb3_);
  get("fpv_open", open_);
  get("fpv_close", close_);
  get("fpv_is_open", is_open_);
  get("fpv_scan", scan_);
  get("fpv_stop_scan", stop_scan_);
  get("fpv_watch", watch_);
  get("fpv_idle", idle_);
  get("fpv_set_gain", set_gain_);
  get("fpv_set_diversity", set_diversity_);
  get("fpv_set_comb", set_comb_);
  get("fpv_last_error", last_error_);
  get("fpv_status_json", status_json_);
  get("fpv_pilots_json", pilots_json_);
  get("fpv_channels_json", channels_json_);
  if (all && api_version_() != FPV_API_VERSION) {
    all = false;
    error_ = L"fpvcam_engine.dll is another version than this program expects";
  }
  if (!all) {
    FreeLibrary(module_);
    module_ = nullptr;
  }
  return all;
}

std::string Engine::text(TextFn fn) {
  if (!fn) return {};
  std::string out(4096, '\0');
  for (int tries = 0; tries < 4; tries++) {
    const int n = fn(out.data(), static_cast<int>(out.size()));
    if (n < 0) return {};
    if (static_cast<size_t>(n) < out.size()) {
      out.resize(static_cast<size_t>(n));
      return out;
    }
    out.assign(static_cast<size_t>(n) + 1024, '\0');  // it was cut short: again with room
  }
  return {};
}

int Engine::request_usb3(std::string *detail) {
  char buf[512] = "";
  const int r = request_usb3_(buf, sizeof buf);
  if (detail) *detail = buf;
  return r;
}

}  // namespace fpvcam
