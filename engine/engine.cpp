// FPVCam radio engine: kepyur's Radio behind the C API in fpvcam_engine.h.
//
// Modelled on kepyur's own front ends (web/kepyur_web.cpp, native/tools/kp_live.cpp). Every exported function
// catches all exceptions: the caller is built with another compiler and cannot take one.
//
// SPDX-License-Identifier: GPL-2.0-only
#include "fpvcam_engine.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <fcntl.h>
#include <stdlib.h>
#include <libusb.h>
#include <windows.h>
#include <mmsystem.h>

// <windows.h> defines these as empty words; kepyur uses them as names (hdz/symbol_kind.h).
#undef NEAR
#undef FAR

#include "log.h"
#include "radio.h"
#include "receiver.h"
#include "rules.h"
#include "session.h"
#include "spectrum.h"
#include "usbmode.h"

extern "C" void fpvcam_compat_set_note(void (*fn)(const char *));  // compat/compat_win.cpp

namespace {

std::unique_ptr<kp::Radio> g_radio;
std::mutex g_open_m;  // open / close / shutdown, one at a time
fpv_frame_fn g_on_frame = nullptr;
fpv_log_fn g_on_log = nullptr;
void *g_user = nullptr;
bool g_timer_period = false;
DWORD g_old_class = 0;  // the process's priority class before fpv_init raised it (0: not changed)

std::mutex g_err_m;
std::string g_err;

// The watched HDZero picture's shape as the status last had it: 1 = 16:9, 0 = 4:3, -1 = not known yet.
std::atomic<int> g_hdz_wide{-1};

void set_error(const std::string &s) {
  std::lock_guard<std::mutex> l(g_err_m);
  g_err = s;
}

int copy_out(const std::string &s, char *buf, int cap) {
  if (buf && cap > 0) {
    const size_t n = s.size() < static_cast<size_t>(cap - 1) ? s.size() : static_cast<size_t>(cap - 1);
    std::memcpy(buf, s.data(), n);
    buf[n] = 0;
  }
  return static_cast<int>(s.size());
}

std::string jstr(const std::string &s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if (static_cast<unsigned char>(c) < 0x20) continue;
    o += c;
  }
  return o + "\"";
}

std::string jnum(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.10g", v);
  return b;
}

void on_log(kp::LogLevel l, const char *line) {
  if (g_on_log) g_on_log(g_user, static_cast<int>(l), line);
}

// Decoder thread.
void on_frame(const kp::Frame &f) {
  if (!g_on_frame) return;
  fpv_frame o{};
  o.data = f.data;
  o.width = f.width;
  o.height = f.height;
  o.y0 = f.y0;
  o.y1 = f.y1;
  if (f.std) {
    o.kind = FPV_KIND_ANALOG;
    o.analog_std = std::strcmp(f.std->name, "PAL") == 0 ? FPV_STD_PAL : FPV_STD_NTSC;
    o.aspect_num = 4, o.aspect_den = 3;
  } else {
    // HDZero (dsp/hdz/mode.h): 1080p30 is always shown at 16:9 and the 540 modes at 4:3; 720p60 at the camera's
    // shape, which the VTX's status packet says (the status's "aspect").
    o.kind = FPV_KIND_HDZERO;
    o.analog_std = FPV_STD_NONE;
    const bool wide = f.width >= 1440 || (f.width > 720 && g_hdz_wide.load() == 1);
    o.aspect_num = wide ? 16 : 4, o.aspect_den = wide ? 9 : 3;
  }
  g_on_frame(g_user, &o);
}

std::string port_path(libusb_device *d) {
  uint8_t ports[8];
  const int n = libusb_get_port_numbers(d, ports, 8);
  std::string s;
  for (int i = 0; i < n; i++) s += (i ? "." : "") + std::to_string(ports[i]);
  return s;
}

// 1 found, 0 none, < 0 libusb failed.
int find_adapter(fpv_adapter &a) {
  libusb_context *ctx = nullptr;
  if (libusb_init(&ctx) != 0) {
    set_error("libusb_init failed");
    return -1;
  }
  libusb_device **list = nullptr;
  const ssize_t n = libusb_get_device_list(ctx, &list);
  int found = 0;
  for (ssize_t i = 0; i < n && !found; i++) {
    libusb_device_descriptor dd{};
    if (libusb_get_device_descriptor(list[i], &dd) != 0) continue;
    if (wsdr::realtek_pid(dd.idVendor, dd.idProduct) != wsdr::kPid8812bu) continue;
    a = {};
    a.vid = dd.idVendor;
    a.pid = dd.idProduct;
    a.bus = libusb_get_bus_number(list[i]);
    std::snprintf(a.port, sizeof a.port, "%s", port_path(list[i]).c_str());
    a.superspeed = libusb_get_device_speed(list[i]) >= LIBUSB_SPEED_SUPER ? 1 : 0;
    found = 1;
  }
  if (list) libusb_free_device_list(list, 1);
  libusb_exit(ctx);
  return found;
}

template <class F>
int guarded(F &&f) {
  try {
    return f();
  } catch (const std::exception &e) {
    set_error(e.what());
  } catch (...) {
    set_error("unknown error");
  }
  return FPV_ERR_OTHER;
}

template <class F>
int with_open_radio(F &&f) {
  return guarded([&]() -> int {
    if (!g_radio) return FPV_ERR_NOT_INIT;
    if (!g_radio->is_open()) return FPV_ERR_NOT_OPEN;
    f(*g_radio);
    return FPV_OK;
  });
}

kp::Kind kind_of(int k) { return k == FPV_KIND_HDZERO ? kp::Kind::Hdz : kp::Kind::Analog; }

}  // namespace

extern "C" {

FPV_API int FPV_CALL fpv_api_version(void) { return FPV_API_VERSION; }

FPV_API int FPV_CALL fpv_init(fpv_frame_fn frame, fpv_log_fn log, void *user) {
  return guarded([&]() -> int {
#if defined(__AVX2__)
    __builtin_cpu_init();
    if (!__builtin_cpu_supports("avx2") || !__builtin_cpu_supports("fma")) {
      set_error("this build of FPVCam needs a CPU with AVX2");
      return FPV_ERR_CPU;
    }
#endif
    std::lock_guard<std::mutex> l(g_open_m);
    if (g_radio) return FPV_OK;
    _set_fmode(_O_BINARY);  // recordings are binary: no newline translation in files opened without a mode
    // 1 ms sleeps and timed waits (the default granularity is up to 15.6 ms)
    g_timer_period = timeBeginPeriod(1) == TIMERR_NOERROR;
    // High priority class: see fpvcam_compat_setpriority (compat/compat_win.cpp) for how the threads then rank.
    // (FPVCAM_PRIORITY=0 in the environment leaves the class alone, to compare.)
    const char *pri = getenv("FPVCAM_PRIORITY");
    g_old_class = pri && pri[0] == '0' ? 0 : GetPriorityClass(GetCurrentProcess());
    if (g_old_class && !SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS)) g_old_class = 0;
    // A program without a visible window (a tray icon) is one Windows 11 may slow down to save power, and whose
    // timer resolution it may ignore. Neither is wanted while receiving.
    PROCESS_POWER_THROTTLING_STATE pt{};
    pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    pt.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    pt.StateMask = 0;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof pt);
    g_on_frame = frame;
    g_on_log = log;
    g_user = user;
    kp::set_log_sink(on_log);
    fpvcam_compat_set_note([](const char *text) { KP_LOGI("%s", text); });
    g_radio = std::make_unique<kp::Radio>(on_frame);
    return FPV_OK;
  });
}

FPV_API void FPV_CALL fpv_shutdown(void) {
  guarded([&]() -> int {
    std::lock_guard<std::mutex> l(g_open_m);
    if (g_radio) g_radio->close();
    g_radio.reset();
    kp::set_log_sink(nullptr);
    g_on_frame = nullptr;
    g_on_log = nullptr;
    if (g_timer_period) timeEndPeriod(1);
    g_timer_period = false;
    if (g_old_class) SetPriorityClass(GetCurrentProcess(), g_old_class);
    g_old_class = 0;
    return FPV_OK;
  });
}

FPV_API void FPV_CALL fpv_set_log_debug(int on) { kp::set_log_debug(on != 0); }

FPV_API int FPV_CALL fpv_last_error(char *buf, int cap) {
  std::lock_guard<std::mutex> l(g_err_m);
  return copy_out(g_err, buf, cap);
}

FPV_API int FPV_CALL fpv_is_supported(uint16_t vid, uint16_t pid) {
  return wsdr::realtek_pid(vid, pid) == wsdr::kPid8812bu ? 1 : 0;
}

FPV_API int FPV_CALL fpv_find_adapter(fpv_adapter *out) {
  int r = -1;
  guarded([&]() -> int {
    fpv_adapter a{};
    r = find_adapter(a);
    if (r == 1 && out) *out = a;
    return FPV_OK;
  });
  return r;
}

FPV_API int FPV_CALL fpv_request_usb3(char *text, int cap) {
  int result = FPV_USB3_FAILED;
  std::string name = "Failed";
  guarded([&]() -> int {
    fpv_adapter a{};
    const int found = find_adapter(a);
    if (found < 0) {
      name = "Failed: libusb";
      return FPV_OK;
    }
    if (!found) {
      result = FPV_USB3_NOT_FOUND, name = "NotFound";
      return FPV_OK;
    }
    if (a.superspeed) {
      result = FPV_USB3_NOT_NEEDED, name = "NotNeeded";
      return FPV_OK;
    }
    std::string detail;
    const wsdr::Usb3Switch r = wsdr::request_usb3(wsdr::kPid8812bu, a.bus, a.port, &detail);
    name = std::string(wsdr::usb3_switch_name(r)) + (detail.empty() ? "" : ": " + detail);
    switch (r) {
      case wsdr::Usb3Switch::NotNeeded: result = FPV_USB3_NOT_NEEDED; break;
      case wsdr::Usb3Switch::Unsupported: result = FPV_USB3_UNSUPPORTED; break;
      case wsdr::Usb3Switch::AlreadyTried: result = FPV_USB3_ALREADY_TRIED; break;
      case wsdr::Usb3Switch::Requested: result = FPV_USB3_REQUESTED; break;
      default: result = FPV_USB3_FAILED; break;
    }
    return FPV_OK;
  });
  copy_out(name, text, cap);
  return result;
}

FPV_API int FPV_CALL fpv_open(void) {
  if (!g_radio) return FPV_ERR_NOT_INIT;
  std::lock_guard<std::mutex> l(g_open_m);
  try {
    g_hdz_wide = -1;
    g_radio->open(-1);
    return FPV_OK;
  } catch (const wsdr::OpenError &e) {
    set_error(e.what());
    switch (e.kind) {
      case wsdr::OpenError::NotFound: return FPV_ERR_NOT_FOUND;
      case wsdr::OpenError::Permission: return FPV_ERR_ACCESS;
      case wsdr::OpenError::Busy: return FPV_ERR_BUSY;
      default: return FPV_ERR_OTHER;
    }
  } catch (const std::exception &e) {
    set_error(e.what());
  } catch (...) {
    set_error("unknown error");
  }
  return FPV_ERR_OTHER;
}

FPV_API void FPV_CALL fpv_close(void) {
  guarded([&]() -> int {
    std::lock_guard<std::mutex> l(g_open_m);
    if (g_radio) g_radio->close();
    return FPV_OK;
  });
}

FPV_API int FPV_CALL fpv_is_open(void) {
  int r = 0;
  guarded([&]() -> int {
    r = g_radio && g_radio->is_open() ? 1 : 0;
    return FPV_OK;
  });
  return r;
}

FPV_API int FPV_CALL fpv_is_superspeed(void) {
  int r = 0;
  guarded([&]() -> int {
    r = g_radio && g_radio->is_open() && g_radio->superspeed() ? 1 : 0;
    return FPV_OK;
  });
  return r;
}

FPV_API int FPV_CALL fpv_scan(int systems, double prefer_hz, int prefer_kind) {
  if (systems < FPV_SYSTEMS_ANALOG || systems > FPV_SYSTEMS_BOTH) systems = FPV_SYSTEMS_BOTH;
  return with_open_radio([&](kp::Radio &r) { r.scan(systems, prefer_hz, kind_of(prefer_kind)); });
}

FPV_API int FPV_CALL fpv_stop_scan(void) {
  return with_open_radio([&](kp::Radio &r) { r.stop_scan(); });
}

FPV_API int FPV_CALL fpv_watch(double hz, int kind) {
  return with_open_radio([&](kp::Radio &r) {
    g_hdz_wide = -1;
    r.watch(hz, kind_of(kind));
  });
}

FPV_API int FPV_CALL fpv_idle(void) {
  return with_open_radio([&](kp::Radio &r) { r.idle(); });
}

FPV_API int FPV_CALL fpv_stream_test(int rate_sel, double seconds) {
  return with_open_radio([&](kp::Radio &r) { r.stream_test(rate_sel, seconds); });
}

FPV_API void FPV_CALL fpv_set_gain(double db) {
  guarded([&]() -> int {
    if (g_radio) g_radio->set_gain(db >= FPV_GAIN_AUTO ? kp::Radio::kGainAuto : db);
    return FPV_OK;
  });
}

FPV_API void FPV_CALL fpv_set_diversity(int d) {
  guarded([&]() -> int {
    if (g_radio)
      g_radio->set_diversity(d == FPV_DIVERSITY_BEST      ? kp::Diversity::Best
                             : d == FPV_DIVERSITY_COMBINE ? kp::Diversity::Combine
                                                          : kp::Diversity::One);
    return FPV_OK;
  });
}

FPV_API void FPV_CALL fpv_set_comb(int on) {
  guarded([&]() -> int {
    if (g_radio) g_radio->set_comb(on != 0);
    return FPV_OK;
  });
}

FPV_API void FPV_CALL fpv_set_low_latency(int on) {
  guarded([&]() -> int {
    if (g_radio) g_radio->set_strips(on != 0);
    return FPV_OK;
  });
}

FPV_API int FPV_CALL fpv_status_json(char *buf, int cap) {
  std::string s = "{}";
  guarded([&]() -> int {
    if (g_radio) s = g_radio->status_json();
    if (s.find("\"aspect\":\"16:9\"") != std::string::npos) g_hdz_wide = 1;
    else if (s.find("\"aspect\":\"4:3\"") != std::string::npos) g_hdz_wide = 0;
    return FPV_OK;
  });
  return copy_out(s, buf, cap);
}

FPV_API int FPV_CALL fpv_pilots_json(char *buf, int cap) {
  std::string s = "[";
  guarded([&]() -> int {
    if (!g_radio) return FPV_OK;
    for (const kp::Pilot &p : g_radio->pilots()) {
      if (s.size() > 1) s += ",";
      s += "{\"kind\":" + std::to_string(p.kind == kp::Kind::Hdz ? FPV_KIND_HDZERO : FPV_KIND_ANALOG) +
           ",\"hz\":" + jnum(p.hz) + ",\"mhz\":" + jnum(p.hz / 1e6) + ",\"name\":" + jstr(p.name) +
           ",\"std\":" + jstr(p.std_name) + ",\"snr_db\":" + jnum(p.snr_db) + ",\"evm_db\":" + jnum(p.evm_db) +
           ",\"bars\":" + std::to_string(p.bars()) + "}";
    }
    return FPV_OK;
  });
  s += "]";
  return copy_out(s, buf, cap);
}

FPV_API int FPV_CALL fpv_channels_json(char *buf, int cap) {
  std::string s;
  guarded([&]() -> int {
    s = "{\"analog\":[";
    bool first = true;
    for (const auto &c : kp::fpv_channels()) {
      s += std::string(first ? "" : ",") + "{\"name\":\"" + c.name + "\",\"mhz\":" +
           std::to_string(static_cast<int>(c.mhz)) + "}";
      first = false;
    }
    s += "],\"hdzero\":[";
    first = true;
    for (const auto &c : kp::kHdzChannels) {
      s += std::string(first ? "" : ",") + "{\"name\":\"" + c.first + "\",\"mhz\":" +
           std::to_string(static_cast<int>(c.second / 1e6)) + "}";
      first = false;
    }
    s += "]}";
    return FPV_OK;
  });
  return copy_out(s, buf, cap);
}

}  // extern "C"
