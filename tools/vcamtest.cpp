// fpvcam_vcamtest: try the virtual camera without the radio or the tray app.
//
//   fpvcam_vcamtest list                  the video capture devices Windows shows
//   fpvcam_vcamtest host [SECONDS]        make the FPVCam camera and feed it a moving test pattern (default: until
//                                         Enter is pressed); --no-feed: make the camera only (it shows its card)
//   fpvcam_vcamtest grab [FILE.bmp] [N]   open the FPVCam camera as a program would, read N pictures (default 90),
//                                         report the format and rate, save the last one; --type INDEX: in that
//                                         one of the camera's formats
//
// Without registering anything (FPVCAM_BUS_LOCAL=1 in the environment of both):
//   fpvcam_vcamtest grab ... --direct FPVCamSource.dll    the camera's source loaded into this program
//   fpvcam_vcamtest feed [SECONDS]                        the test pattern for it, from a second program
//
//   fpvcam_vcamtest scale PREFIX                          the tray app's picture path alone: pictures in each of
//                                                         the radio's sizes through its scaler, saved as
//                                                         PREFIX-<name>.bmp as the camera would show them
//
// The camera's DLL must be registered first (regsvr32 FPVCamSource.dll, as administrator, from a folder outside
// the user's profile).
// SPDX-License-Identifier: GPL-2.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <initguid.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mfvirtualcamera.h>
#include <mmsystem.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <winrt/base.h>

#include "../app/video_out.h"
#include "../common/framebus.h"
#include "../common/ids.h"
#include "../common/pixels.h"

#pragma comment(lib, "mfplat")
#pragma comment(lib, "mf")
#pragma comment(lib, "mfreadwrite")
#pragma comment(lib, "mfuuid")
#pragma comment(lib, "mfsensorgroup")
#pragma comment(lib, "winmm")

using winrt::com_ptr;

namespace {

int fail(const char *what, HRESULT hr) {
  fprintf(stderr, "%s: 0x%08X\n", what, static_cast<unsigned>(hr));
  return 1;
}

struct Device {
  std::wstring name, link;
  com_ptr<IMFActivate> activate;
};

HRESULT devices(std::vector<Device> &out) {
  com_ptr<IMFAttributes> attrs;
  HRESULT hr = MFCreateAttributes(attrs.put(), 1);
  if (FAILED(hr)) return hr;
  attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
  IMFActivate **list = nullptr;
  UINT32 count = 0;
  hr = MFEnumDeviceSources(attrs.get(), &list, &count);
  if (FAILED(hr)) return hr;
  for (UINT32 i = 0; i < count; i++) {
    Device d;
    wchar_t *text = nullptr;
    UINT32 len = 0;
    if (SUCCEEDED(list[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &text, &len))) {
      d.name = text;
      CoTaskMemFree(text);
    }
    if (SUCCEEDED(list[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &text, &len))) {
      d.link = text;
      CoTaskMemFree(text);
    }
    d.activate.attach(list[i]);
    out.push_back(std::move(d));
  }
  CoTaskMemFree(list);
  return S_OK;
}

// Colour bars, a grey ramp and a white block that crosses the picture once every two seconds.
void pattern(std::vector<uint8_t> &bgrx, int w, int h, unsigned frame) {
  static const uint8_t bars[8][3] = {{235, 235, 235}, {235, 235, 16}, {16, 235, 235}, {16, 235, 16},
                                     {235, 16, 235},  {235, 16, 16},  {16, 16, 235},  {16, 16, 16}};
  const int box = static_cast<int>(frame % 120) * (w - 80) / 119;
  for (int y = 0; y < h; y++) {
    uint8_t *p = bgrx.data() + static_cast<size_t>(y) * w * 4;
    for (int x = 0; x < w; x++, p += 4) {
      if (y >= h * 3 / 4) {
        p[0] = p[1] = p[2] = static_cast<uint8_t>(x * 255 / (w - 1));
      } else {
        const uint8_t *c = bars[x * 8 / w];
        p[2] = c[0], p[1] = c[1], p[0] = c[2];
      }
      if (x >= box && x < box + 80 && y >= h / 2 - 40 && y < h / 2 + 40) p[0] = p[1] = p[2] = 255;
      p[3] = 0;
    }
  }
}

// camera: make the virtual camera for the time of the run (host); else only feed the bus (feed).
int host(int seconds, bool feed, bool make_camera) {
  com_ptr<IMFVirtualCamera> camera;
  HRESULT hr = S_OK;
  if (make_camera) {
    hr = MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_Session,
                               MFVirtualCameraAccess_CurrentUser, fpvcam::kCameraName, fpvcam::kSourceClsidText, nullptr,
                               0, camera.put());
    if (FAILED(hr)) return fail("MFCreateVirtualCamera", hr);
    hr = camera->Start(nullptr);
    if (FAILED(hr))
      return fail("IMFVirtualCamera::Start (is FPVCamSource.dll registered, outside the user profile?)", hr);
    printf("camera \"%ls\" started%s\n", fpvcam::kCameraName, feed ? ", feeding a test pattern" : "");
  } else {
    printf("feeding a test pattern to the frame bus\n");
  }
  fflush(stdout);

  timeBeginPeriod(1);
  fpvcam::FrameBus bus;
  std::vector<uint8_t> bgrx(static_cast<size_t>(fpvcam::kBusWidth) * fpvcam::kBusHeight * 4),
      nv12(fpvcam::kBusFrameBytes);
  const ULONGLONG t0 = GetTickCount64();
  unsigned frame = 0, published = 0;
  bool was_open = false;
  HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
  for (;;) {
    if (seconds > 0 && GetTickCount64() - t0 >= static_cast<ULONGLONG>(seconds) * 1000) break;
    if (seconds <= 0 && WaitForSingleObject(in, 0) == WAIT_OBJECT_0) break;  // Enter
    if (feed) {
      if (!bus.is_open() && frame % 30 == 0) bus.open();  // exists once a program has opened the camera
      if (bus.is_open() != was_open) {
        was_open = bus.is_open();
        printf("frame bus %s\n", was_open ? "open: a program is using the camera" : "closed");
        fflush(stdout);
      }
      if (bus.is_open()) {
        pattern(bgrx, fpvcam::kBusWidth, fpvcam::kBusHeight, frame);
        fpvcam::bgrx_to_nv12(bgrx.data(), fpvcam::kBusWidth * 4, fpvcam::kBusWidth, fpvcam::kBusHeight, nv12.data(), false);
        bus.publish(nv12.data(), fpvcam::kBusLive);
        published++;
      }
    }
    frame++;
    Sleep(16);
  }
  timeEndPeriod(1);
  if (feed && bus.is_open())
    printf("published %u pictures; the camera delivered %lld samples\n", published,
           static_cast<long long>(bus.header()->reader_samples));
  if (camera) {
    hr = camera->Remove();
    printf("camera removed: 0x%08X\n", static_cast<unsigned>(hr));
  }
  return 0;
}

bool save_bmp(const wchar_t *path, const std::vector<uint8_t> &bgr, int w, int h) {
  FILE *f = nullptr;
  if (_wfopen_s(&f, path, L"wb") != 0 || !f) return false;
  const int row = (w * 3 + 3) & ~3;
  BITMAPFILEHEADER fh{};
  BITMAPINFOHEADER ih{};
  fh.bfType = 0x4D42;
  fh.bfOffBits = sizeof fh + sizeof ih;
  fh.bfSize = fh.bfOffBits + row * h;
  ih.biSize = sizeof ih;
  ih.biWidth = w;
  ih.biHeight = h;  // bottom-up
  ih.biPlanes = 1;
  ih.biBitCount = 24;
  fwrite(&fh, sizeof fh, 1, f);
  fwrite(&ih, sizeof ih, 1, f);
  std::vector<uint8_t> line(row);
  for (int y = h - 1; y >= 0; y--) {
    memcpy(line.data(), bgr.data() + static_cast<size_t>(y) * w * 3, static_cast<size_t>(w) * 3);
    fwrite(line.data(), row, 1, f);
  }
  fclose(f);
  return true;
}

void yuv_to_bgr(int y, int u, int v, uint8_t *bgr) {  // BT.709, 16-235
  const double c = 1.164 * (y - 16), d = u - 128, e = v - 128;
  const auto clip = [](double x) { return static_cast<uint8_t>(std::clamp(x, 0.0, 255.0)); };
  bgr[2] = clip(c + 1.793 * e);
  bgr[1] = clip(c - 0.213 * d - 0.533 * e);
  bgr[0] = clip(c + 2.112 * d);
}

// The camera's media source straight from its DLL, in this process: no registration, no Frame Server.
HRESULT direct_source(const wchar_t *dll, IMFMediaSource **source) {
  const HMODULE module = LoadLibraryW(dll);
  if (!module) return HRESULT_FROM_WIN32(GetLastError());
  using GetClassObject = HRESULT(STDAPICALLTYPE *)(REFCLSID, REFIID, LPVOID *);
  const auto get = reinterpret_cast<GetClassObject>(GetProcAddress(module, "DllGetClassObject"));
  if (!get) return E_NOINTERFACE;
  com_ptr<IClassFactory> factory;
  HRESULT hr = get(fpvcam::kSourceClsid, IID_PPV_ARGS(factory.put()));
  if (FAILED(hr)) return hr;
  com_ptr<IMFActivate> activate;
  hr = factory->CreateInstance(nullptr, IID_PPV_ARGS(activate.put()));
  if (FAILED(hr)) return hr;
  com_ptr<IMFAttributes> as_attributes;  // (what Frame Server asks the activator for too)
  hr = activate->QueryInterface(IID_PPV_ARGS(as_attributes.put()));
  if (FAILED(hr)) return hr;
  return activate->ActivateObject(IID_PPV_ARGS(source));
}

int grab(const wchar_t *file, int count, const wchar_t *direct_dll, int type_index) {
  HRESULT hr = S_OK;
  com_ptr<IMFMediaSource> source;
  if (direct_dll) {
    hr = direct_source(direct_dll, source.put());
    if (FAILED(hr)) return fail("the source from its DLL", hr);
  } else {
    std::vector<Device> list;
    hr = devices(list);
    if (FAILED(hr)) return fail("MFEnumDeviceSources", hr);
    Device *dev = nullptr;
    for (auto &d : list)
      if (d.name == fpvcam::kCameraName) dev = &d;
    if (!dev) {
      fprintf(stderr, "no camera named \"%ls\" (is the host or the FPVCam app running?)\n", fpvcam::kCameraName);
      return 2;
    }
    hr = dev->activate->ActivateObject(IID_PPV_ARGS(source.put()));
    if (FAILED(hr)) return fail("ActivateObject", hr);
  }
  com_ptr<IMFSourceReader> reader;
  hr = MFCreateSourceReaderFromMediaSource(source.get(), nullptr, reader.put());
  if (FAILED(hr)) return fail("MFCreateSourceReaderFromMediaSource", hr);

  const DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
  reader->SetStreamSelection(stream, TRUE);  // (the source offers its stream unselected, as Frame Server expects)
  printf("native types:\n");
  for (DWORD i = 0;; i++) {
    com_ptr<IMFMediaType> t;
    if (FAILED(reader->GetNativeMediaType(stream, i, t.put()))) break;
    GUID sub{};
    UINT32 w = 0, h = 0, num = 0, den = 0;
    t->GetGUID(MF_MT_SUBTYPE, &sub);
    MFGetAttributeSize(t.get(), MF_MT_FRAME_SIZE, &w, &h);
    MFGetAttributeRatio(t.get(), MF_MT_FRAME_RATE, &num, &den);
    printf("  %lu: %.4s %ux%u %u/%u\n", i, reinterpret_cast<const char *>(&sub.Data1), w, h, num, den);
  }
  if (type_index >= 0) {
    com_ptr<IMFMediaType> want;
    hr = reader->GetNativeMediaType(stream, static_cast<DWORD>(type_index), want.put());
    if (SUCCEEDED(hr)) hr = reader->SetCurrentMediaType(stream, nullptr, want.get());
    if (FAILED(hr)) return fail("choosing the type", hr);
  }
  com_ptr<IMFMediaType> type;
  hr = reader->GetCurrentMediaType(stream, type.put());
  if (FAILED(hr)) return fail("GetCurrentMediaType", hr);
  GUID sub{};
  UINT32 w = 0, h = 0;
  type->GetGUID(MF_MT_SUBTYPE, &sub);
  MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &w, &h);
  const bool nv12 = sub == MFVideoFormat_NV12, yuy2 = sub == MFVideoFormat_YUY2;
  printf("reading %.4s %ux%u\n", reinterpret_cast<const char *>(&sub.Data1), w, h);
  fflush(stdout);

  std::vector<uint8_t> last;
  int got = 0;
  LONGLONG first = 0, final = 0;
  const ULONGLONG t0 = GetTickCount64();
  while (got < count && GetTickCount64() - t0 < 20000) {
    DWORD flags = 0;
    LONGLONG time = 0;
    com_ptr<IMFSample> sample;
    hr = reader->ReadSample(stream, 0, nullptr, &flags, &time, sample.put());
    if (FAILED(hr)) return fail("ReadSample", hr);
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    if (!sample) continue;
    if (!got) first = time;
    final = time;
    got++;
    com_ptr<IMFMediaBuffer> buffer;
    if (FAILED(sample->ConvertToContiguousBuffer(buffer.put()))) continue;
    BYTE *data = nullptr;
    DWORD len = 0;
    if (SUCCEEDED(buffer->Lock(&data, nullptr, &len))) {
      last.assign(data, data + len);
      buffer->Unlock();
    }
  }
  if (got < 2) {
    fprintf(stderr, "only %d picture(s) in %llu ms\n", got, GetTickCount64() - t0);
    return 3;
  }
  printf("%d pictures, %.2f a second, %zu bytes each\n", got, (got - 1) * 1e7 / static_cast<double>(final - first),
         last.size());

  std::vector<uint8_t> bgr(static_cast<size_t>(w) * h * 3);
  if (nv12 && last.size() >= static_cast<size_t>(w) * h * 3 / 2) {
    for (UINT32 y = 0; y < h; y++)
      for (UINT32 x = 0; x < w; x++) {
        const uint8_t *uv = last.data() + static_cast<size_t>(w) * h + static_cast<size_t>(y / 2) * w + (x & ~1u);
        yuv_to_bgr(last[static_cast<size_t>(y) * w + x], uv[0], uv[1], &bgr[(static_cast<size_t>(y) * w + x) * 3]);
      }
  } else if (yuy2 && last.size() >= static_cast<size_t>(w) * h * 2) {
    for (UINT32 y = 0; y < h; y++)
      for (UINT32 x = 0; x < w; x++) {
        const uint8_t *p = last.data() + (static_cast<size_t>(y) * w + (x & ~1u)) * 2;
        yuv_to_bgr(p[(x & 1) * 2], p[1], p[3], &bgr[(static_cast<size_t>(y) * w + x) * 3]);
      }
  } else {
    printf("(format not saved)\n");
    return 0;
  }
  if (save_bmp(file, bgr, static_cast<int>(w), static_cast<int>(h)))
    printf("saved %ls\n", file);
  else
    fprintf(stderr, "cannot write %ls\n", file);
  reader = nullptr;
  source->Shutdown();
  return 0;
}

// The tray app's picture path without the radio or the camera: this program plays the camera's side of the frame
// bus, hands VideoOut pictures the way the engine does, and saves what comes out.
int scale(const std::wstring &prefix) {
  SetEnvironmentVariableW(L"FPVCAM_BUS_LOCAL", L"1");
  fpvcam::FrameBus bus;
  if (!bus.create()) {
    fprintf(stderr, "frame bus: error %lu\n", GetLastError());
    return 1;
  }
  fpvcam::VideoOut out;
  out.start();
  struct Case {
    const char *name;
    int w, h, an, ad;
  };
  static const Case cases[] = {{"ntsc-720x484", 720, 484, 4, 3},       {"pal-720x576", 720, 576, 4, 3},
                               {"hdzero-960x720", 960, 720, 4, 3},     {"hdzero-720x536", 720, 536, 4, 3},
                               {"hdzero-1440x1080", 1440, 1080, 16, 9}, {"odd-719x483", 719, 483, 4, 3}};
  const int W = fpvcam::kBusWidth, H = fpvcam::kBusHeight;
  std::vector<uint8_t> nv12(fpvcam::kBusFrameBytes), bgr(static_cast<size_t>(W) * H * 3), rgbx;
  int rc = 0;
  for (const Case &c : cases) {
    // the engine's order is R, G, B, X: the pattern is made as B, G, R, X and swapped
    rgbx.assign(static_cast<size_t>(c.w) * c.h * 4, 0);
    pattern(rgbx, c.w, c.h, 30);
    for (size_t i = 0; i < rgbx.size(); i += 4) std::swap(rgbx[i], rgbx[i + 2]);
    // a one pixel white frame around the picture, to see that no edge is cut off or doubled
    for (int x = 0; x < c.w; x++)
      for (int k = 0; k < 3; k++) rgbx[static_cast<size_t>(x) * 4 + k] = rgbx[(static_cast<size_t>(c.h - 1) * c.w + x) * 4 + k] = 255;
    for (int y = 0; y < c.h; y++)
      for (int k = 0; k < 3; k++) rgbx[static_cast<size_t>(y) * c.w * 4 + k] = rgbx[(static_cast<size_t>(y) * c.w + c.w - 1) * 4 + k] = 255;
    fpv_frame f{};
    f.data = rgbx.data();
    f.width = c.w, f.height = c.h, f.y0 = 0, f.y1 = c.h;
    f.aspect_num = c.an, f.aspect_den = c.ad;
    LONG flags = 0;
    LONG64 got = 0;
    const DWORD t0 = GetTickCount();
    LARGE_INTEGER q0{}, q1{}, qf{};
    QueryPerformanceFrequency(&qf);
    int sent = 0;
    while (GetTickCount() - t0 < 3000) {
      bus.note_sample();  // "a program is reading the camera"
      out.on_frame(&f);
      sent++;
      Sleep(10);
      got = bus.read(nv12.data(), &flags);
      if (got && (flags & fpvcam::kBusLive) && GetTickCount() - t0 > 600) break;
    }
    if (!(flags & fpvcam::kBusLive)) {
      printf("%-18s no picture came through\n", c.name);
      rc = 1;
      continue;
    }
    // time 200 pictures through the scaler
    const LONG64 before = bus.frames();
    QueryPerformanceCounter(&q0);
    for (int i = 0; i < 200; i++) {
      bus.note_sample();
      const LONG64 n = bus.frames();
      out.on_frame(&f);
      for (int spin = 0; bus.frames() == n && spin < 2000; spin++) Sleep(0);
    }
    QueryPerformanceCounter(&q1);
    const double ms = (q1.QuadPart - q0.QuadPart) * 1000.0 / qf.QuadPart / std::max<LONG64>(1, bus.frames() - before);
    bus.read(nv12.data(), &flags);
    const uint8_t *uv = nv12.data() + static_cast<size_t>(W) * H;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++)
        yuv_to_bgr(nv12[static_cast<size_t>(y) * W + x], uv[static_cast<size_t>(y / 2) * W + (x & ~1)],
                   uv[static_cast<size_t>(y / 2) * W + (x | 1)], &bgr[(static_cast<size_t>(y) * W + x) * 3]);
    // where the picture starts and ends on the middle line (the bars at the sides are black, luma 16)
    int left = 0, right = W - 1;
    const uint8_t *mid = nv12.data() + static_cast<size_t>(H / 2) * W;
    while (left < W && mid[left] < 40) left++;
    while (right > 0 && mid[right] < 40) right--;
    const std::wstring file = prefix + L"-" + std::wstring(c.name, c.name + strlen(c.name)) + L".bmp";
    save_bmp(file.c_str(), bgr, W, H);
    printf("%-18s shown %d wide (columns %d to %d), %.2f ms a picture, top-left luma %d, saved %ls\n", c.name,
           right - left + 1, left, right, ms, nv12[static_cast<size_t>(left)], file.c_str());
  }
  out.stop();
  return rc;
}

}  // namespace

int wmain(int argc, wchar_t **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: fpvcam_vcamtest list | host [SECONDS] [--no-feed] | feed [SECONDS] |\n"
                    "       grab [FILE.bmp] [N] [--type INDEX] [--direct FPVCamSource.dll] | scale PREFIX\n");
    return 64;
  }
  winrt::init_apartment();
  HRESULT hr = MFStartup(MF_VERSION);
  if (FAILED(hr)) return fail("MFStartup", hr);
  int rc = 64;
  const std::wstring cmd = argv[1];
  if (cmd == L"list") {
    std::vector<Device> list;
    hr = devices(list);
    if (FAILED(hr)) {
      rc = fail("MFEnumDeviceSources", hr);
    } else {
      for (const auto &d : list) printf("%ls\n    %ls\n", d.name.c_str(), d.link.c_str());
      if (list.empty()) printf("(no cameras)\n");
      rc = 0;
    }
  } else if (cmd == L"host") {
    int seconds = 0;
    bool feed = true;
    for (int i = 2; i < argc; i++) {
      if (std::wstring(argv[i]) == L"--no-feed")
        feed = false;
      else
        seconds = _wtoi(argv[i]);
    }
    rc = host(seconds, feed, true);
  } else if (cmd == L"feed") {
    rc = host(argc > 2 ? _wtoi(argv[2]) : 0, true, false);
  } else if (cmd == L"grab") {
    const wchar_t *file = L"fpvcam_grab.bmp", *direct = nullptr;
    int count = 90, type_index = -1, positional = 0;
    for (int i = 2; i < argc; i++) {
      const std::wstring a = argv[i];
      if (a == L"--direct" && i + 1 < argc)
        direct = argv[++i];
      else if (a == L"--type" && i + 1 < argc)
        type_index = _wtoi(argv[++i]);
      else if (positional++ == 0)
        file = argv[i];
      else
        count = std::max(2, _wtoi(argv[i]));
    }
    rc = grab(file, count, direct, type_index);
  } else if (cmd == L"scale") {
    rc = scale(argc > 2 ? argv[2] : L"fpvcam_scale");
  } else {
    fprintf(stderr, "unknown command\n");
  }
  MFShutdown();
  return rc;
}
