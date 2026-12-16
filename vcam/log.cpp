// SPDX-License-Identifier: GPL-2.0-only
#include "pch.h"

#include <cstdarg>
#include <cstdio>

namespace fpvcam {
namespace {

std::mutex g_log_m;
int g_to_file = -1;  // -1: not looked up yet
wchar_t g_path[MAX_PATH];

bool to_file() {
  if (g_to_file >= 0) return g_to_file != 0;
  DWORD on = 0, size = sizeof on;
  RegGetValueW(HKEY_LOCAL_MACHINE, L"Software\\FPVCam", L"SourceLog", RRF_RT_REG_DWORD, nullptr, &on, &size);
  if (GetEnvironmentVariableW(L"FPVCAM_SOURCE_LOG", nullptr, 0) != 0) on = 1;  // (for a program that loads the DLL itself)
  g_to_file = on ? 1 : 0;
  if (g_to_file) {
    wchar_t tmp[MAX_PATH];
    const DWORD n = GetTempPathW(MAX_PATH, tmp);
    if (n == 0 || n >= MAX_PATH || swprintf_s(g_path, L"%sFPVCamSource.log", tmp) < 0) g_to_file = 0;
  }
  return g_to_file != 0;
}

}  // namespace

void log_line(const wchar_t *fmt, ...) {
  wchar_t text[1024];
  va_list ap;
  va_start(ap, fmt);
  _vsnwprintf_s(text, _countof(text), _TRUNCATE, fmt, ap);
  va_end(ap);
  wchar_t line[1200];
  SYSTEMTIME t;
  GetLocalTime(&t);
  swprintf_s(line, L"%02u:%02u:%02u.%03u [FPVCamSource %lu] %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
             GetCurrentProcessId(), text);
  OutputDebugStringW(line);
  std::lock_guard<std::mutex> l(g_log_m);
  if (!to_file()) return;
  FILE *f = nullptr;
  if (_wfopen_s(&f, g_path, L"a, ccs=UTF-8") == 0 && f) {
    fputws(line, f);
    fclose(f);
  }
}

void log_hr(const char *function, int line, HRESULT hr) {
  log_line(L"%hs:%d failed 0x%08X", function, line, static_cast<unsigned>(hr));
}

}  // namespace fpvcam
