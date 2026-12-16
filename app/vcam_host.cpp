// SPDX-License-Identifier: GPL-2.0-only
#include "vcam_host.h"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfvirtualcamera.h>

#include "../common/ids.h"

namespace fpvcam {

bool VcamHost::start() {
  if (camera_) return true;
  error_.clear();
  HRESULT hr = S_OK;
  if (!mf_started_) {
    hr = MFStartup(MF_VERSION);
    if (FAILED(hr)) {
      error_ = L"Media Foundation did not start.";
      return false;
    }
    mf_started_ = true;
  }
  // Is the camera's media source registered? (Asked first, for a plain message: without it the calls below fail
  // with "class not registered" or "access denied" depending on the Windows build.)
  HKEY key = nullptr;
  const std::wstring path = std::wstring(L"Software\\Classes\\CLSID\\") + kSourceClsidText + L"\\InprocServer32";
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
    error_ = L"The camera component (FPVCamSource.dll) is not registered. Run the FPVCam installer.";
    return false;
  }
  RegCloseKey(key);

  IMFVirtualCamera *camera = nullptr;
  hr = MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_Session,
                             MFVirtualCameraAccess_CurrentUser, kCameraName, kSourceClsidText, nullptr, 0, &camera);
  if (SUCCEEDED(hr)) {
    hr = camera->Start(nullptr);
    if (FAILED(hr)) {
      camera->Remove();
      camera->Release();
      camera = nullptr;
    }
  }
  if (FAILED(hr)) {
    wchar_t text[260];
    swprintf_s(text,
               hr == E_ACCESSDENIED ? L"Windows refused to create the camera (access denied, 0x%08X). Check that "
                                      L"camera access is on in Settings > Privacy & security > Camera."
                                    : L"Windows did not create the camera (0x%08X).",
               static_cast<unsigned>(hr));
    error_ = text;
    return false;
  }
  camera_ = camera;
  return true;
}

void VcamHost::stop() {
  if (camera_) {
    camera_->Remove();  // (not Shutdown first: that would shut the source down twice and keep the camera listed)
    camera_->Release();
    camera_ = nullptr;
  }
  if (mf_started_) {
    MFShutdown();
    mf_started_ = false;
  }
}

}  // namespace fpvcam
