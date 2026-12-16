// SPDX-License-Identifier: GPL-2.0-only
#include "applog.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>

#include "config.h"
#include "engine.h"

namespace fpvcam {
namespace {

std::mutex g_lock;
FILE *g_file = nullptr;
long long g_bytes = 0;
constexpr long long kMaxBytes = 4 << 20;  // then the file starts over (the full one becomes the .old one)

void open_locked() {
  const std::wstring path = log_path();
  WIN32_FILE_ATTRIBUTE_DATA info{};
  const bool exists = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) != 0;
  if (exists && (info.nFileSizeHigh || info.nFileSizeLow > 256 * 1024)) {
    const std::wstring old = config_dir() + L"\\FPVCam.old.log";
    MoveFileExW(path.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
  }
  g_file = _wfsopen(path.c_str(), L"ab", _SH_DENYNO);
  g_bytes = 0;
}

}  // namespace

std::wstring log_path() { return config_dir() + L"\\FPVCam.log"; }

void log_open() {
  std::lock_guard<std::mutex> l(g_lock);
  if (!g_file) open_locked();
}

void log_close() {
  std::lock_guard<std::mutex> l(g_lock);
  if (g_file) fclose(g_file);
  g_file = nullptr;
}

void log_text(const char *utf8) {
  if (!utf8) return;
  SYSTEMTIME t;
  GetLocalTime(&t);
  std::lock_guard<std::mutex> l(g_lock);
  if (!g_file) return;
  const int n = fprintf(g_file, "%04d-%02d-%02d %02d:%02d:%02d.%03d %s\r\n", t.wYear, t.wMonth, t.wDay, t.wHour,
                        t.wMinute, t.wSecond, t.wMilliseconds, utf8);
  fflush(g_file);
  if (n > 0) g_bytes += n;
  if (g_bytes > kMaxBytes) {
    fclose(g_file);
    g_file = nullptr;
    const std::wstring old = config_dir() + L"\\FPVCam.old.log";
    MoveFileExW(log_path().c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
    open_locked();
  }
#ifdef _DEBUG
  OutputDebugStringA(utf8);
  OutputDebugStringA("\n");
#endif
}

void log_text(const std::wstring &line) { log_text(narrow(line).c_str()); }

void logf(const wchar_t *format, ...) {
  wchar_t text[1024];
  va_list args;
  va_start(args, format);
  _vsnwprintf_s(text, _countof(text), _TRUNCATE, format, args);
  va_end(args);
  log_text(narrow(text).c_str());
}

}  // namespace fpvcam
