// FPVCam: what the user chose, kept in %APPDATA%\FPVCam\config.json.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <string>

namespace fpvcam {

struct Config {
  double mhz = 5769;          // the channel to watch (R4)
  int kind = 0;               // FPV_KIND_*: analog
  bool scan_on_start = true;  // scan first and watch what is found (else go straight to mhz)
  int scan_systems = 3;       // FPV_SYSTEMS_*: both
  int diversity = 0;          // FPV_DIVERSITY_*: one antenna
  bool gain_auto = true;
  double gain_db = 30;        // used when gain_auto is off
  bool comb = false;          // analog comb filter
  bool engine_debug = false;  // more in the log file

  bool load();  // false: no file yet (the defaults stand)
  bool save() const;
};

std::wstring config_dir();  // %APPDATA%\FPVCam, made if missing

}  // namespace fpvcam
