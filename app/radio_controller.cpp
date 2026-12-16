// SPDX-License-Identifier: GPL-2.0-only
#include "radio_controller.h"

#include <objbase.h>

#include <cmath>

#include "../common/adapters.h"
#include "applog.h"
#include "json.h"

namespace fpvcam {
namespace {

VideoOut *g_video = nullptr;  // for the engine's callbacks (one engine, one program)

void FPV_CALL engine_frame(void *, const fpv_frame *frame) {
  if (g_video) g_video->on_frame(frame);
}

void FPV_CALL engine_log(void *, int, const char *line) { log_text(line); }

const wchar_t *kind_text(int kind) { return kind == FPV_KIND_HDZERO ? L"HDZero" : L"analog"; }

std::vector<Channel> channels_of(const Json &list) {
  std::vector<Channel> out;
  for (const Json &c : list.items()) out.push_back({c["name"].str(), c["mhz"].integer()});
  return out;
}

bool same(const RadioStatus &a, const RadioStatus &b) {
  if (a.state != b.state || a.title != b.title || a.detail != b.detail || a.usb3 != b.usb3 || a.mhz != b.mhz ||
      a.kind != b.kind || a.channel != b.channel || a.standard != b.standard || a.locked != b.locked ||
      a.bars != b.bars || a.usb_unstable != b.usb_unstable || a.scan_step != b.scan_step ||
      a.scan_steps != b.scan_steps || a.camera_ok != b.camera_ok || a.camera_in_use != b.camera_in_use ||
      a.camera_error != b.camera_error || std::fabs(a.fps - b.fps) >= 0.5 || a.found.size() != b.found.size() ||
      a.adapters.size() != b.adapters.size())
    return false;
  for (size_t i = 0; i < a.found.size(); i++)
    if (a.found[i].kind != b.found[i].kind || a.found[i].mhz != b.found[i].mhz || a.found[i].bars != b.found[i].bars ||
        a.found[i].std_name != b.found[i].std_name)
      return false;
  for (size_t i = 0; i < a.adapters.size(); i++)
    if (a.adapters[i].instance_id != b.adapters[i].instance_id || a.adapters[i].service != b.adapters[i].service)
      return false;
  return true;
}

}  // namespace

std::wstring RadioStatus::line() const {
  if (detail.empty()) return title;
  if (title.empty()) return detail;
  return title + L": " + detail;
}

void RadioController::start(HWND notify, UINT message, const Config &config) {
  if (thread_.joinable()) return;
  notify_ = notify;
  message_ = message;
  config_ = config;
  g_video = &video_;
  const int r = engine_.init(engine_frame, engine_log, nullptr);
  if (r != FPV_OK) {
    logf(L"engine: init failed (%d): %s", r, widen(engine_.last_error()).c_str());
    working_.state = RadioState::Fatal;
    working_.title = L"FPVCam cannot run on this PC";
    working_.detail = r == FPV_ERR_CPU ? L"Its processor lacks AVX2" : widen(engine_.last_error());
  } else {
    engine_.set_log_debug(config.engine_debug);
    // The driver helper has its own copy of the list of supported adapters: say so if it has fallen behind.
    for (const UsbId &id : kSupportedAdapters)
      if (!engine_.is_supported(id.vid, id.pid))
        logf(L"note: %04X:%04X is in common/adapters.h but the engine does not support it", id.vid, id.pid);
    const Json table = Json::parse(engine_.channels_json());
    analog_ = channels_of(table["analog"]);
    hdzero_ = channels_of(table["hdzero"]);
  }
  {
    std::lock_guard<std::mutex> l(lock_);
    quit_ = false;
    shared_ = working_;
  }
  thread_ = std::thread([this] { run(); });
}

void RadioController::stop() {
  if (!thread_.joinable()) return;
  {
    std::lock_guard<std::mutex> l(lock_);
    quit_ = true;
  }
  wake_.notify_all();
  thread_.join();
  engine_.shutdown();
  g_video = nullptr;
}

void RadioController::post(Command c) {
  {
    std::lock_guard<std::mutex> l(lock_);
    queue_.push_back(std::move(c));
  }
  wake_.notify_all();
}

void RadioController::scan(int systems) {
  Command c{Command::Scan};
  c.systems = systems;
  post(c);
}
void RadioController::watch(double mhz, int kind) {
  Command c{Command::Watch};
  c.mhz = mhz;
  c.kind = kind;
  post(c);
}
void RadioController::idle() { post(Command{Command::Idle}); }
void RadioController::apply(const Config &config) {
  Command c{Command::Apply};
  c.config = config;
  post(c);
}
void RadioController::devices_changed() { post(Command{Command::Devices}); }
void RadioController::resume() { post(Command{Command::Resume}); }

void RadioController::release() {
  post(Command{Command::Release});
  std::unique_lock<std::mutex> l(lock_);
  released_cv_.wait_for(l, std::chrono::seconds(15), [&] { return released_ || quit_; });
}

RadioStatus RadioController::status() const {
  std::lock_guard<std::mutex> l(lock_);
  return shared_;
}

std::wstring RadioController::channel_text(double mhz, int kind) const {
  const auto &table = kind == FPV_KIND_HDZERO ? hdzero_ : analog_;
  wchar_t text[80];
  for (const Channel &c : table) {
    if (std::fabs(c.mhz - mhz) < 0.5) {
      swprintf_s(text, L"%s %d MHz %s", widen(c.name).c_str(), c.mhz, kind_text(kind));
      return text;
    }
  }
  swprintf_s(text, L"%.0f MHz %s", mhz, kind_text(kind));
  return text;
}

void RadioController::set(RadioState state, const std::wstring &title, const std::wstring &detail) {
  if (working_.state != state || working_.title != title)
    logf(L"state: %s%s%s", title.c_str(), detail.empty() ? L"" : L": ", detail.c_str());
  working_.state = state;
  working_.title = title;
  working_.detail = detail;
  if (state != RadioState::Watching) {
    working_.locked = false;
    working_.fps = 0;
    working_.bars = 0;
    working_.standard.clear();
  }
  if (state != RadioState::Scanning) working_.scan_step = working_.scan_steps = 0;
  publish();
}

void RadioController::publish() {
  working_.camera_ok = vcam_.running();
  working_.camera_error = vcam_.error();
  working_.camera_in_use = video_.camera_in_use();
  // What the camera shows while no video comes.
  if (working_.state == RadioState::Watching)
    video_.set_card(L"No signal", working_.detail);
  else
    video_.set_card(working_.title, working_.detail);
  bool changed;
  {
    std::lock_guard<std::mutex> l(lock_);
    changed = !same(shared_, working_);
    if (changed) shared_ = working_;
  }
  if (changed && notify_) PostMessageW(notify_, message_, 0, 0);
}

void RadioController::push_settings() {
  engine_.set_gain(config_.gain_auto ? FPV_GAIN_AUTO : config_.gain_db);
  engine_.set_diversity(config_.diversity);
  engine_.set_comb(config_.comb);
  engine_.set_log_debug(config_.engine_debug);
}

void RadioController::close_adapter() {
  if (engine_.is_open()) {
    engine_.close();
    log_text("adapter closed");
  }
  bad_since_ = 0;
}

void RadioController::look_for_adapter() {
  devices_dirty_ = false;
  const ULONGLONG now = GetTickCount64();
  working_.adapters = list_adapters(engine_);
  const Adapter *ready = nullptr;
  for (const Adapter &a : working_.adapters)
    if (a.winusb() && !ready) ready = &a;
  if (working_.adapters.empty()) {
    retry_at_ = now + 5000;
    set(RadioState::NoAdapter, L"No adapter", L"Plug in an RTL8812BU Wi-Fi adapter");
    return;
  }
  if (!ready) {
    retry_at_ = now + 5000;
    set(RadioState::NeedsDriver, L"The adapter needs the WinUSB driver",
        L"Right-click the FPVCam icon, then Adapter > Switch to WinUSB driver");
    return;
  }
  fpv_adapter usb{};
  if (engine_.find_adapter(&usb) != 1) {
    // Windows lists it, the USB library does not yet: it is still starting (or just changed driver).
    retry_at_ = now + 1000;
    set(RadioState::Opening, L"Starting the adapter", L"");
    return;
  }
  if (!usb.superspeed) {
    std::string text;
    const int r = engine_.request_usb3(&text);
    logf(L"usb3: %s", widen(text).c_str());
    if (r == FPV_USB3_REQUESTED) {
      usb3_at_ = now;
      set(RadioState::Usb3, L"Starting the adapter", L"Switching it to USB 3");
      return;
    }
  }
  open_adapter();
}

void RadioController::open_adapter() {
  set(RadioState::Opening, L"Starting the adapter", L"");
  push_settings();
  const int r = engine_.open();  // (about 5 s: the chip's firmware is loaded)
  const ULONGLONG now = GetTickCount64();
  if (r == FPV_OK) {
    const Json j = Json::parse(engine_.status_json());
    working_.usb3 = j["usb3"].boolean();
    logf(L"adapter open: %s, USB %d", widen(j["chip"].str()).c_str(), working_.usb3 ? 3 : 2);
    if (!working_.usb3) {
      close_adapter();
      retry_at_ = now + 30000;
      set(RadioState::SlowPort, L"The adapter is on a USB 2 port",
          L"Video needs USB 3: use a USB 3 port (usually blue) and no USB 2 hub or extension lead");
      return;
    }
    begin();
    return;
  }
  const std::wstring why = widen(engine_.last_error());
  logf(L"adapter open failed (%d): %s", r, why.c_str());
  switch (r) {
    case FPV_ERR_NOT_FOUND:
      retry_at_ = now + 2000;
      set(RadioState::NoAdapter, L"No adapter", L"Plug in an RTL8812BU Wi-Fi adapter");
      break;
    case FPV_ERR_BUSY:
      retry_at_ = now + 3000;
      set(RadioState::OpenFailed, L"The adapter is in use", L"Another program has it open");
      break;
    case FPV_ERR_ACCESS:
      retry_at_ = now + 5000;
      set(RadioState::OpenFailed, L"The adapter could not be opened", L"Windows refused access to it");
      break;
    case FPV_ERR_CPU:
      set(RadioState::Fatal, L"FPVCam cannot run on this PC", L"Its processor lacks AVX2");
      break;
    default:
      retry_at_ = now + 5000;
      set(RadioState::OpenFailed, L"The adapter could not be started", why);
  }
}

void RadioController::begin() {
  bad_since_ = 0;
  const bool scan_now = want_scan_ || (config_.scan_on_start && !scanned_once_);
  want_scan_ = false;
  scanned_once_ = true;
  if (scan_now) {
    engine_.scan(config_.scan_systems, config_.mhz * 1e6, config_.kind);
    set(RadioState::Scanning, L"Scanning", L"Looking for video signals");
  } else {
    engine_.watch(config_.mhz * 1e6, config_.kind);
    working_.mhz = config_.mhz;
    working_.kind = config_.kind;
    set(RadioState::Watching, L"No signal", channel_text(config_.mhz, config_.kind));
  }
}

void RadioController::handle(const Command &c) {
  const bool open = engine_.is_open() && working_.state != RadioState::Released;
  switch (c.type) {
    case Command::Scan:
      config_.scan_systems = c.systems;
      if (open) {
        engine_.scan(c.systems, config_.mhz * 1e6, config_.kind);
        set(RadioState::Scanning, L"Scanning", L"Looking for video signals");
      } else {
        want_scan_ = true;  // once the adapter is open
      }
      break;
    case Command::Watch:
      config_.mhz = c.mhz;
      config_.kind = c.kind;
      want_scan_ = false;
      scanned_once_ = true;  // a channel was picked by hand: no scan in its place
      if (open) {
        if (working_.state == RadioState::Scanning) engine_.stop_scan();
        engine_.watch(c.mhz * 1e6, c.kind);
        working_.mhz = c.mhz;
        working_.kind = c.kind;
        working_.locked = false;
        set(RadioState::Watching, L"No signal", channel_text(c.mhz, c.kind));
      }
      break;
    case Command::Idle:
      if (open) {
        if (working_.state == RadioState::Scanning) engine_.stop_scan();
        engine_.idle();
        set(RadioState::Idle, L"Stopped", L"Pick a channel from the FPVCam icon's menu");
      }
      break;
    case Command::Apply: {
      const bool retune = c.config.gain_auto != config_.gain_auto || c.config.gain_db != config_.gain_db ||
                          c.config.diversity != config_.diversity || c.config.comb != config_.comb;
      const double mhz = config_.mhz;
      const int kind = config_.kind;
      config_ = c.config;
      config_.mhz = mhz;  // the channel is changed with Watch, not here
      config_.kind = kind;
      push_settings();
      // The settings take effect from the next tune: tune again to what is being watched.
      if (retune && open && working_.state == RadioState::Watching) engine_.watch(working_.mhz * 1e6, working_.kind);
      break;
    }
    case Command::Devices:
      devices_dirty_ = true;
      break;
    case Command::Release:
      close_adapter();
      set(RadioState::Released, L"Changing the adapter's driver", L"");
      {
        std::lock_guard<std::mutex> l(lock_);
        released_ = true;
      }
      released_cv_.notify_all();
      break;
    case Command::Resume: {
      std::lock_guard<std::mutex> l(lock_);
      released_ = false;
    }
      devices_dirty_ = true;
      retry_at_ = 0;
      set(RadioState::Starting, L"Looking for an adapter", L"");
      break;
  }
}

void RadioController::poll() {
  const Json j = Json::parse(engine_.status_json());
  const ULONGLONG now = GetTickCount64();
  if (!j.is_object()) return;
  // The receiver keeps itself going through stream faults; when it gives up (the adapter was unplugged), start over.
  const std::string rx = j["rx_state"].str();
  const bool bad = !j["open"].boolean() || rx == "lost" || rx == "error" || rx == "closed";
  if (!bad) {
    bad_since_ = 0;
  } else if (!bad_since_) {
    bad_since_ = now;
  } else if (now - bad_since_ > 2500) {
    logf(L"receiver %s: %s", widen(rx).c_str(), widen(j["rx_error"].str()).c_str());
    close_adapter();
    devices_dirty_ = true;
    retry_at_ = now + 1000;
    set(RadioState::Starting, L"The adapter stopped", L"Starting it again");
    return;
  }

  working_.found.clear();
  for (const Json &p : j["pilots"].items()) {
    FoundSignal f;
    f.kind = p["kind"].str() == "hdz" || p["kind"].str() == "hdzero" ? FPV_KIND_HDZERO : FPV_KIND_ANALOG;
    f.mhz = p["mhz"].num();
    f.name = p["name"].str();
    f.std_name = p["std"].str();
    f.bars = p["bars"].integer();
    working_.found.push_back(std::move(f));
  }
  working_.usb_unstable = j["usb_unstable"].boolean();

  const std::string mode = j["mode"].str();
  if (mode == "scan") {
    working_.scan_step = j["scan_step"].integer();
    working_.scan_steps = j["scan_steps"].integer();
    wchar_t text[80];
    if (working_.scan_steps > 0)
      swprintf_s(text, L"Channel %d of %d, %zu found", std::min(working_.scan_step + 1, working_.scan_steps),
                 working_.scan_steps, working_.found.size());
    else
      swprintf_s(text, L"Looking for video signals");
    working_.state = RadioState::Scanning;
    working_.title = L"Scanning";
    working_.detail = text;
    working_.locked = false;
  } else if (mode == "watch") {
    const Json &w = j["watch"];
    const bool was_scanning = working_.state == RadioState::Scanning;
    working_.kind = w["kind"].str() == "analog" ? FPV_KIND_ANALOG : FPV_KIND_HDZERO;
    working_.mhz = w["mhz"].num(working_.mhz);
    working_.channel = w["name"].str();
    working_.locked = w["locked"].boolean();
    working_.fps = w["fps"].num();
    working_.bars = w["bars"].integer();
    working_.standard = working_.kind == FPV_KIND_ANALOG ? j["video"]["std"].str() : j["hdz_format"].str();
    if (was_scanning) {
      // The scan ended and the radio went to what it found (or back to the channel it had): that is the channel now.
      config_.mhz = working_.mhz;
      config_.kind = working_.kind;
      logf(L"scan done: %zu found, watching %s", working_.found.size(),
           channel_text(working_.mhz, working_.kind).c_str());
    }
    std::wstring what = channel_text(working_.mhz, working_.kind);
    if (working_.locked && !working_.standard.empty()) what += L" " + widen(working_.standard);
    if (working_.kind == FPV_KIND_HDZERO && j.has("hdz_decoded") && !j["hdz_decoded"].boolean() && !working_.locked)
      what += L" (a mode FPVCam cannot show: " + widen(j["hdz_format"].str()) + L")";
    working_.state = RadioState::Watching;
    working_.title = working_.locked ? L"Receiving" : L"No signal";
    working_.detail = what;
  } else if (mode == "idle" && working_.state == RadioState::Scanning) {
    // The scan found nothing and the radio stopped. Wait on the chosen channel instead: the picture then comes up
    // by itself when its transmitter is switched on.
    logf(L"scan done: nothing found, watching %s", channel_text(config_.mhz, config_.kind).c_str());
    engine_.watch(config_.mhz * 1e6, config_.kind);
    working_.mhz = config_.mhz;
    working_.kind = config_.kind;
    working_.locked = false;
    working_.state = RadioState::Watching;
    working_.title = L"No signal";
    working_.detail = channel_text(config_.mhz, config_.kind);
  } else if (mode == "idle" && working_.state != RadioState::Idle) {
    working_.state = RadioState::Idle;
    working_.title = L"Stopped";
    working_.detail = L"Pick a channel from the FPVCam icon's menu";
    working_.locked = false;
  }
  publish();
}

void RadioController::tick() {
  const ULONGLONG now = GetTickCount64();
  // The camera is asked for again now and then if it could not be made (the installer may be running right now).
  if (!vcam_.running() && now >= camera_retry_at_) {
    camera_retry_at_ = now + 10000;
    const std::wstring before = vcam_.error();
    if (vcam_.start()) log_text("camera: created");
    else if (vcam_.error() != before) logf(L"camera: %s", vcam_.error().c_str());
    publish();
  }
  switch (working_.state) {
    case RadioState::Fatal:
    case RadioState::Released:
      break;
    case RadioState::Usb3: {
      // The adapter drops off the bus and comes back in 1 to 3 s, at USB 3 if the port and cable can.
      const ULONGLONG waited = now - usb3_at_;
      if (waited < 1000) break;
      fpv_adapter usb{};
      const bool back = engine_.find_adapter(&usb) == 1;
      if (back && (usb.superspeed || waited >= 3000)) {
        working_.adapters = list_adapters(engine_);
        open_adapter();
      } else if (waited > 10000) {
        retry_at_ = 0;
        set(RadioState::Starting, L"Looking for an adapter", L"");
      }
      break;
    }
    case RadioState::Idle:
    case RadioState::Scanning:
    case RadioState::Watching:
      if (devices_dirty_) {
        devices_dirty_ = false;
        working_.adapters = list_adapters(engine_);
      }
      poll();
      break;
    default:  // Starting, NoAdapter, NeedsDriver, Opening, SlowPort, OpenFailed
      if (devices_dirty_ || now >= retry_at_) look_for_adapter();
      else publish();  // (the camera's part of the status)
  }
}

void RadioController::run() {
  SetThreadDescription(GetCurrentThread(), L"FPVCam radio controller");
  const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  if (working_.state != RadioState::Fatal) set(RadioState::Starting, L"Looking for an adapter", L"");
  else publish();
  for (;;) {
    std::deque<Command> commands;
    {
      std::unique_lock<std::mutex> l(lock_);
      wake_.wait_for(l, std::chrono::milliseconds(400), [&] { return quit_ || !queue_.empty(); });
      if (quit_) break;
      commands.swap(queue_);
    }
    for (const Command &c : commands) handle(c);
    tick();
  }
  close_adapter();
  vcam_.stop();
  if (SUCCEEDED(com)) CoUninitialize();
}

}  // namespace fpvcam
