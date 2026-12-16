// FPVCam: the virtual camera's lifetime. Windows 11 makes the camera for as long as this program asks for it
// (MFCreateVirtualCamera, session lifetime): it is there while FPVCam runs and gone when it exits.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <string>

struct IMFVirtualCamera;

namespace fpvcam {

class VcamHost {
 public:
  ~VcamHost() { stop(); }
  // On a thread with COM initialised. False: error() says why (most often: the camera's DLL is not registered,
  // which the installer does).
  bool start();
  void stop();
  bool running() const { return camera_ != nullptr; }
  const std::wstring &error() const { return error_; }

 private:
  IMFVirtualCamera *camera_ = nullptr;
  bool mf_started_ = false;
  std::wstring error_;
};

}  // namespace fpvcam
