// FPVCam frame bus: how pictures get from the tray app to the virtual camera.
//
// The camera's media source (vcam/) runs inside the Windows Frame Server service, in session 0, while FPVCam.exe
// runs in the user's session. They share one NV12 picture of fixed size through a named section:
//   - the camera creates it (a service may create Global\ sections; an ordinary program may only open them), with
//     an ACL that lets the logged-in user write;
//   - the app opens it, retrying until a program has opened the camera, and copies each new picture in;
//   - a sequence counter guards the copy (odd while the writer is in it), so the reader never shows half a picture.
// An event beside it wakes the camera when a picture arrives.
//
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <windows.h>
#include <sddl.h>

#include <cstdint>
#include <cstring>
#include <string>

namespace fpvcam {

// Global\: one name for every session, as the two ends are in different ones. With FPVCAM_BUS_LOCAL set in the
// environment of both ends the names are this session's instead: for trying the camera source inside an ordinary
// program (fpvcam_vcamtest --direct), which may not create Global\ objects.
inline std::wstring bus_name(const wchar_t *what) {
  const bool local = GetEnvironmentVariableW(L"FPVCAM_BUS_LOCAL", nullptr, 0) != 0;
  return std::wstring(local ? L"Local\\" : L"Global\\") + L"FPVCam" + what + L".v1";
}
inline constexpr uint32_t kBusMagic = 0x43565046;  // "FPVC"
inline constexpr uint32_t kBusVersion = 1;
inline constexpr uint32_t kBusWidth = 1280, kBusHeight = 720;
inline constexpr uint32_t kBusFrameBytes = kBusWidth * kBusHeight * 3 / 2;  // NV12: Y plane, then interleaved UV
inline constexpr uint32_t kBusHeaderBytes = 256;

// Bits of BusHeader::flags, set by the writer.
inline constexpr LONG kBusLive = 1;  // the picture is received video (not a "no signal" card)

struct BusHeader {
  uint32_t magic, version, width, height, frame_bytes, header_bytes;
  volatile LONG flags;
  LONG pad0;
  volatile LONG64 seq;             // odd while a picture is being copied in
  volatile LONG64 frames;          // pictures published
  volatile LONG64 writer_tick;     // GetTickCount64() at the last publish
  volatile LONG64 reader_tick;     // GetTickCount64() at the camera's last delivered sample
  volatile LONG64 reader_samples;  // samples the camera has delivered
};
static_assert(sizeof(BusHeader) <= kBusHeaderBytes);

class FrameBus {
 public:
  FrameBus() = default;
  FrameBus(const FrameBus &) = delete;
  FrameBus &operator=(const FrameBus &) = delete;
  ~FrameBus() { close(); }

  // The camera's side: create the section and event (or open them if another instance has). False if neither
  // worked; GetLastError says why.
  bool create() {
    close();
    // SYSTEM, LOCAL SERVICE and Administrators: everything. Interactive users: read and write (the section),
    // read, signal and wait (the event).
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, FALSE};
    PSECURITY_DESCRIPTOR sd_map = nullptr, sd_evt = nullptr;
    ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;LS)(A;;GA;;;BA)(A;;GRGW;;;IU)",
                                                         SDDL_REVISION_1, &sd_map, nullptr);
    ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;LS)(A;;GA;;;BA)(A;;GRGWGX;;;IU)",
                                                         SDDL_REVISION_1, &sd_evt, nullptr);
    sa.lpSecurityDescriptor = sd_map;
    const std::wstring map_name = bus_name(L"FrameBus"), event_name = bus_name(L"FrameEvent");
    map_ = CreateFileMappingW(INVALID_HANDLE_VALUE, sd_map ? &sa : nullptr, PAGE_READWRITE, 0,
                              kBusHeaderBytes + kBusFrameBytes, map_name.c_str());
    DWORD err = GetLastError();
    writable_ = true;
    if (!map_) map_ = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, map_name.c_str());
    if (!map_) {
      map_ = OpenFileMappingW(FILE_MAP_READ, FALSE, map_name.c_str());
      writable_ = false;
    }
    if (map_) {
      sa.lpSecurityDescriptor = sd_evt;
      event_ = CreateEventW(sd_evt ? &sa : nullptr, FALSE, FALSE, event_name.c_str());
      if (!event_) event_ = OpenEventW(SYNCHRONIZE, FALSE, event_name.c_str());
    }
    if (sd_map) LocalFree(sd_map);
    if (sd_evt) LocalFree(sd_evt);
    if (!map_) {
      SetLastError(err);
      return false;
    }
    if (!map_view(writable_)) return false;
    if (writable_ && head_->magic != kBusMagic) {  // new: the section starts as zeroes
      head_->version = kBusVersion;
      head_->width = kBusWidth;
      head_->height = kBusHeight;
      head_->frame_bytes = kBusFrameBytes;
      head_->header_bytes = kBusHeaderBytes;
      MemoryBarrier();
      head_->magic = kBusMagic;
    }
    return valid();
  }

  // The app's side: open what the camera created. False while no program has opened the camera yet.
  bool open() {
    close();
    map_ = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, bus_name(L"FrameBus").c_str());
    if (!map_) return false;
    writable_ = true;
    event_ = OpenEventW(EVENT_MODIFY_STATE, FALSE, bus_name(L"FrameEvent").c_str());
    if (!map_view(true) || !valid()) {
      close();
      return false;
    }
    return true;
  }

  void close() {
    if (head_) UnmapViewOfFile(head_);
    if (map_) CloseHandle(map_);
    if (event_) CloseHandle(event_);
    head_ = nullptr;
    map_ = nullptr;
    event_ = nullptr;
  }

  bool is_open() const { return head_ != nullptr; }
  bool valid() const {
    return head_ && head_->magic == kBusMagic && head_->version == kBusVersion && head_->width == kBusWidth &&
           head_->height == kBusHeight && head_->frame_bytes == kBusFrameBytes;
  }
  const BusHeader *header() const { return head_; }

  // Writer: copy a whole NV12 picture (kBusFrameBytes) in and wake the camera.
  void publish(const uint8_t *nv12, LONG flags) {
    if (!head_ || !writable_) return;
    InterlockedIncrement64(&head_->seq);  // odd: being written
    std::memcpy(pixels(), nv12, kBusFrameBytes);
    InterlockedExchange(&head_->flags, flags);
    InterlockedExchange64(&head_->writer_tick, static_cast<LONG64>(GetTickCount64()));
    InterlockedIncrement64(&head_->frames);
    InterlockedIncrement64(&head_->seq);  // even: whole
    if (event_) SetEvent(event_);
  }

  // Reader: the newest whole picture into out (kBusFrameBytes). Returns the number of pictures published so far
  // (0: none yet, out untouched). A writer that died mid-copy is given up on after a few milliseconds and its
  // picture taken as it is.
  LONG64 read(uint8_t *out, LONG *flags = nullptr) const {
    if (!head_) return 0;
    const LONG64 n = InterlockedCompareExchange64(&head_->frames, 0, 0);
    if (n == 0) return 0;
    for (int tries = 0;; tries++) {
      const LONG64 s1 = InterlockedCompareExchange64(&head_->seq, 0, 0);
      if ((s1 & 1) && tries < 200) {
        tries < 50 ? YieldProcessor() : Sleep(0);
        continue;
      }
      std::memcpy(out, pixels(), kBusFrameBytes);
      const LONG64 s2 = InterlockedCompareExchange64(&head_->seq, 0, 0);
      if (s1 == s2 || tries >= 200) break;
    }
    if (flags) *flags = InterlockedCompareExchange(&head_->flags, 0, 0);
    return InterlockedCompareExchange64(&head_->frames, 0, 0);
  }

  LONG64 frames() const { return head_ ? InterlockedCompareExchange64(&head_->frames, 0, 0) : 0; }
  // Has the writer published within the last ms milliseconds?
  bool writer_alive(ULONGLONG ms = 1500) const {
    if (!head_) return false;
    const LONG64 t = InterlockedCompareExchange64(&head_->writer_tick, 0, 0);
    return t != 0 && GetTickCount64() - static_cast<ULONGLONG>(t) < ms;
  }
  // Has the camera delivered a sample within the last ms milliseconds (is anything watching)?
  bool reader_alive(ULONGLONG ms = 1500) const {
    if (!head_) return false;
    const LONG64 t = InterlockedCompareExchange64(&head_->reader_tick, 0, 0);
    return t != 0 && GetTickCount64() - static_cast<ULONGLONG>(t) < ms;
  }
  void note_sample() {
    if (!head_ || !writable_) return;
    InterlockedExchange64(&head_->reader_tick, static_cast<LONG64>(GetTickCount64()));
    InterlockedIncrement64(&head_->reader_samples);
  }
  // Reader: wait up to ms for the writer's next publish. True if it was signalled.
  bool wait(DWORD ms) const {
    if (!event_) {
      Sleep(ms);
      return false;
    }
    return WaitForSingleObject(event_, ms) == WAIT_OBJECT_0;
  }

 private:
  bool map_view(bool write) {
    head_ = static_cast<BusHeader *>(MapViewOfFile(map_, write ? FILE_MAP_READ | FILE_MAP_WRITE : FILE_MAP_READ, 0, 0,
                                                   kBusHeaderBytes + kBusFrameBytes));
    return head_ != nullptr;
  }
  uint8_t *pixels() const { return reinterpret_cast<uint8_t *>(head_) + kBusHeaderBytes; }

  HANDLE map_ = nullptr, event_ = nullptr;
  BusHeader *head_ = nullptr;
  bool writable_ = false;
};

}  // namespace fpvcam
