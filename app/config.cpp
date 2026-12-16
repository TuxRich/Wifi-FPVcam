// SPDX-License-Identifier: GPL-2.0-only
#include "config.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdio>
#include <vector>

#include "json.h"

namespace fpvcam {

std::wstring config_dir() {
  std::wstring dir;
  PWSTR roaming = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_CREATE, nullptr, &roaming))) dir = roaming;
  CoTaskMemFree(roaming);
  if (dir.empty()) dir = L".";
  dir += L"\\FPVCam";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir;
}

bool Config::load() {
  FILE *f = nullptr;
  if (_wfopen_s(&f, (config_dir() + L"\\config.json").c_str(), L"rb") != 0 || !f) return false;
  std::string text;
  char buf[4096];
  for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0 && text.size() < (1u << 20);) text.append(buf, n);
  fclose(f);
  const Json j = Json::parse(text);
  if (!j.is_object()) return false;
  const Config d;  // the defaults, for what the file lacks
  mhz = std::clamp(j["mhz"].num(d.mhz), 4900.0, 6100.0);
  kind = j["kind"].integer(d.kind) == 1 ? 1 : 0;
  scan_on_start = j["scan_on_start"].boolean(d.scan_on_start);
  scan_systems = std::clamp(j["scan_systems"].integer(d.scan_systems), 1, 3);
  diversity = std::clamp(j["diversity"].integer(d.diversity), 0, 2);
  gain_auto = j["gain_auto"].boolean(d.gain_auto);
  gain_db = std::clamp(j["gain_db"].num(d.gain_db), 0.0, 49.0);
  comb = j["comb"].boolean(d.comb);
  engine_debug = j["engine_debug"].boolean(d.engine_debug);
  return true;
}

bool Config::save() const {
  char text[512];
  const int n = snprintf(text, sizeof text,
                         "{\n  \"mhz\": %.3f,\n  \"kind\": %d,\n  \"scan_on_start\": %s,\n  \"scan_systems\": %d,\n"
                         "  \"diversity\": %d,\n  \"gain_auto\": %s,\n  \"gain_db\": %.1f,\n  \"comb\": %s,\n"
                         "  \"engine_debug\": %s\n}\n",
                         mhz, kind, scan_on_start ? "true" : "false", scan_systems, diversity,
                         gain_auto ? "true" : "false", gain_db, comb ? "true" : "false", engine_debug ? "true" : "false");
  if (n <= 0 || n >= static_cast<int>(sizeof text)) return false;
  // Written beside and moved over, so a crash mid-write cannot leave half a file.
  const std::wstring path = config_dir() + L"\\config.json", tmp = path + L".tmp";
  FILE *f = nullptr;
  if (_wfopen_s(&f, tmp.c_str(), L"wb") != 0 || !f) return false;
  const bool ok = fwrite(text, 1, static_cast<size_t>(n), f) == static_cast<size_t>(n);
  fclose(f);
  return ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

}  // namespace fpvcam
