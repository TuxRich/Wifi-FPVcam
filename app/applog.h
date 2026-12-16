// FPVCam: the program's log file, %APPDATA%\FPVCam\FPVCam.log (the previous one is kept as FPVCam.old.log).
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <string>

namespace fpvcam {

void log_open();
void log_close();
void log_text(const char *utf8);        // one line, from any thread
void log_text(const std::wstring &line);
void logf(const wchar_t *format, ...);  // printf style
std::wstring log_path();

}  // namespace fpvcam
