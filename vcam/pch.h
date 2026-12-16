// FPVCam virtual camera source: common includes.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <unknwn.h>
#include <initguid.h>
#include <propvarutil.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mfvirtualcamera.h>
#include <mferror.h>
#include <ks.h>
#include <ksproxy.h>
#include <ksmedia.h>
#include <mmsystem.h>

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// C++/WinRT from the Windows SDK, for winrt::implements and winrt::com_ptr only.
#include <winrt/base.h>

#pragma comment(lib, "mfplat")
#pragma comment(lib, "mf")
#pragma comment(lib, "mfuuid")
#pragma comment(lib, "mfsensorgroup")
#pragma comment(lib, "winmm")

#include "log.h"
#include "../common/ids.h"
#include "../common/framebus.h"
#include "../common/pixels.h"

// Without these, QueryInterface for an interface's bases (IMFMediaSource of IMFMediaSourceEx, ...) would fail:
// winrt::implements answers only for the interfaces it is given.
namespace winrt {
template <>
inline bool is_guid_of<IMFMediaSourceEx>(guid const &id) noexcept {
  return is_guid_of<IMFMediaSourceEx, IMFMediaSource, IMFMediaEventGenerator>(id);
}
template <>
inline bool is_guid_of<IMFMediaStream2>(guid const &id) noexcept {
  return is_guid_of<IMFMediaStream2, IMFMediaStream, IMFMediaEventGenerator>(id);
}
}  // namespace winrt

#define RETURN_IF_FAILED(expr)                                 \
  do {                                                         \
    const HRESULT hr__ = (expr);                               \
    if (FAILED(hr__)) {                                        \
      fpvcam::log_hr(__FUNCTION__, __LINE__, hr__);            \
      return hr__;                                             \
    }                                                          \
  } while (0)

#define RETURN_HR_IF(hr, cond) \
  do {                         \
    if (cond) return (hr);     \
  } while (0)

#define RETURN_HR_IF_NULL(hr, ptr) RETURN_HR_IF(hr, (ptr) == nullptr)
