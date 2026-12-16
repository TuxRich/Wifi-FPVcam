// FPVCam: the worker that runs the radio.
//
// One thread owns the engine and the virtual camera: it looks for an adapter, checks its driver, switches it to
// USB 3, opens it, starts a scan or a watch, and starts over when the adapter goes away. The window thread sends
// it requests and reads a snapshot of where things stand (status()); a message is posted to the window whenever
// that snapshot changes.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <windows.h>

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "config.h"
#include "devices.h"
#include "engine.h"
#include "vcam_host.h"
#include "video_out.h"

namespace fpvcam {

enum class RadioState {
  Starting,
  NoAdapter,    // none plugged in
  NeedsDriver,  // plugged in, but not on the WinUSB driver
  Usb3,         // switching the adapter to USB 3 (it re-enumerates)
  Opening,
  SlowPort,     // on a USB 2 port: too slow for video
  OpenFailed,   // tried again every few seconds
  Fatal,        // not tried again (the CPU is too old for this build)
  Idle,
  Scanning,
  Watching,
  Released,     // kept closed on request (a driver change is under way)
};

struct Channel {
  std::string name;  // "R4"
  int mhz = 0;
};

struct FoundSignal {
  int kind = 0;  // FPV_KIND_*
  double mhz = 0;
  std::string name, std_name;  // "R4", "NTSC"
  int bars = 0;                // 1..4
};

struct RadioStatus {
  RadioState state = RadioState::Starting;
  std::wstring title;   // a few words: "No signal", "Scanning", "No adapter"
  std::wstring detail;  // the rest: "R4 5769 MHz analog", "Plug in ..."
  std::vector<Adapter> adapters;
  bool usb3 = false;
  // while Watching
  double mhz = 0;
  int kind = 0;
  std::string channel;   // "R4", empty off the standard channels
  std::string standard;  // "NTSC", "PAL", or the HDZero mode
  bool locked = false;
  double fps = 0;
  int bars = 0;
  bool usb_unstable = false;
  // while Scanning
  int scan_step = 0, scan_steps = 0;
  std::vector<FoundSignal> found;
  // the camera
  bool camera_ok = false;
  bool camera_in_use = false;
  std::wstring camera_error;

  bool receiving() const { return state == RadioState::Watching && locked; }
  std::wstring line() const;  // title and detail as one line
};

class RadioController {
 public:
  RadioController(Engine &engine, VideoOut &video) : engine_(engine), video_(video) {}
  ~RadioController() { stop(); }

  // The window gets `message` (no parameters) when status() has changed.
  void start(HWND notify, UINT message, const Config &config);
  void stop();

  void scan(int systems);
  void watch(double mhz, int kind);
  void idle();
  void apply(const Config &config);  // the reception settings; re-tunes if watching
  void devices_changed();            // something was plugged in or out
  void release();                    // close the adapter and stay off it; returns once it is closed
  void resume();

  RadioStatus status() const;
  const std::vector<Channel> &analog_channels() const { return analog_; }
  const std::vector<Channel> &hdzero_channels() const { return hdzero_; }

 private:
  struct Command {
    enum Type { Scan, Watch, Idle, Apply, Devices, Release, Resume } type;
    double mhz = 0;
    int kind = 0, systems = 0;
    Config config;
  };

  void run();
  void post(Command c);
  void handle(const Command &c);
  void tick();
  void look_for_adapter();
  void open_adapter();
  void close_adapter();
  void begin();  // after an open: scan or watch, as wanted
  void poll();
  void push_settings();
  void set(RadioState state, const std::wstring &title, const std::wstring &detail);
  void publish();  // working_ -> the shared snapshot, the card and the window
  std::wstring channel_text(double mhz, int kind) const;

  Engine &engine_;
  VideoOut &video_;
  VcamHost vcam_;
  HWND notify_ = nullptr;
  UINT message_ = 0;

  std::thread thread_;
  mutable std::mutex lock_;  // queue_, quit_, shared_, released_
  std::condition_variable wake_, released_cv_;
  std::deque<Command> queue_;
  bool quit_ = false;
  bool released_ = false;
  RadioStatus shared_;

  // the worker's own
  Config config_;
  RadioStatus working_;
  std::vector<Channel> analog_, hdzero_;  // filled before the thread starts
  ULONGLONG retry_at_ = 0, usb3_at_ = 0, bad_since_ = 0, camera_retry_at_ = 0;
  bool devices_dirty_ = true;
  bool scanned_once_ = false;  // the scan on start is done once, not after every replug
  bool want_scan_ = false;
};

}  // namespace fpvcam
