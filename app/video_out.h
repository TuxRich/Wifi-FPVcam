// FPVCam: from the engine's pictures to the virtual camera.
//
// The engine hands over RGBX pictures in the size the video system has (720x484, 720x576, 960x720, ...). The
// camera is always 1280x720 NV12 (common/framebus.h), so each picture is scaled to 720 lines at its own shape
// (4:3 gets black bars left and right) and published. While no pictures come, a card with two lines of text is
// published instead, a few times a second.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../common/framebus.h"
#include "../engine/fpvcam_engine.h"

namespace fpvcam {

class VideoOut {
 public:
  ~VideoOut() { stop(); }
  void start();
  void stop();

  // On an engine thread: takes a copy of a finished picture and returns.
  void on_frame(const fpv_frame *frame);
  // What the camera shows while there is no video.
  void set_card(const std::wstring &title, const std::wstring &detail);

  bool camera_in_use() const { return in_use_; }  // a program is reading the camera
  double fps() const { return fps_; }             // pictures a second going out

 private:
  void run();
  void convert(const std::vector<uint8_t> &rgbx, int w, int h, int aspect_num, int aspect_den);

  std::thread thread_;
  std::mutex lock_;  // pending_*, card_*, quit_
  std::condition_variable wake_;
  bool quit_ = false;
  std::vector<uint8_t> pending_;  // the newest picture not converted yet
  int pending_w_ = 0, pending_h_ = 0, pending_an_ = 4, pending_ad_ = 3;
  bool have_pending_ = false;
  std::wstring card_title_ = L"FPVCam", card_detail_ = L"Starting";
  bool card_changed_ = true;
  std::atomic<bool> in_use_{false};
  std::atomic<double> fps_{0};

  // the worker's own
  FrameBus bus_;
  std::vector<uint8_t> nv12_, card_, y_, u_, v_, row0_, row1_;
  int inner_w_ = -1;  // width of the picture's part of nv12_ as last drawn (-1: nothing drawn)
};

}  // namespace fpvcam
