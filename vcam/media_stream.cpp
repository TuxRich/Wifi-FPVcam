// SPDX-License-Identifier: GPL-2.0-only
#include "pch.h"

#include "media_stream.h"

namespace fpvcam {
namespace {

constexpr UINT32 kWidth = kBusWidth, kHeight = kBusHeight;

HRESULT make_type(REFGUID subtype, UINT32 fps, IMFMediaType **out) {
  winrt::com_ptr<IMFMediaType> t;
  RETURN_IF_FAILED(MFCreateMediaType(t.put()));
  const bool nv12 = subtype == MFVideoFormat_NV12;
  const UINT32 stride = nv12 ? kWidth : kWidth * 2;
  const UINT32 bytes = nv12 ? kWidth * kHeight * 3 / 2 : kWidth * kHeight * 2;
  RETURN_IF_FAILED(t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
  RETURN_IF_FAILED(t->SetGUID(MF_MT_SUBTYPE, subtype));
  RETURN_IF_FAILED(MFSetAttributeSize(t.get(), MF_MT_FRAME_SIZE, kWidth, kHeight));
  RETURN_IF_FAILED(t->SetUINT32(MF_MT_DEFAULT_STRIDE, stride));
  RETURN_IF_FAILED(t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
  RETURN_IF_FAILED(t->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE));
  RETURN_IF_FAILED(t->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE));
  RETURN_IF_FAILED(t->SetUINT32(MF_MT_SAMPLE_SIZE, bytes));
  RETURN_IF_FAILED(MFSetAttributeRatio(t.get(), MF_MT_FRAME_RATE, fps, 1));
  RETURN_IF_FAILED(MFSetAttributeRatio(t.get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
  RETURN_IF_FAILED(t->SetUINT32(MF_MT_AVG_BITRATE, bytes * 8 * fps));
  // what common/pixels.h makes: BT.709, 16-235
  RETURN_IF_FAILED(t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709));
  RETURN_IF_FAILED(t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235));
  *out = t.detach();
  return S_OK;
}

}  // namespace

MediaStream::~MediaStream() { stop_thread(); }

HRESULT MediaStream::Initialize(IMFMediaSource *source, int index) {
  RETURN_HR_IF_NULL(E_POINTER, source);
  _source.copy_from(source);
  _index = index;

  RETURN_IF_FAILED(SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE));
  RETURN_IF_FAILED(SetUINT32(MF_DEVICESTREAM_STREAM_ID, index));
  RETURN_IF_FAILED(SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1));
  RETURN_IF_FAILED(SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, MFFrameSourceTypes_Color));

  RETURN_IF_FAILED(MFCreateEventQueue(_queue.put()));

  // NV12 first: what Media Foundation programs ask for. YUY2: what DirectShow programs know.
  const struct {
    const GUID &subtype;
    UINT32 fps;
  } offers[] = {{MFVideoFormat_NV12, 60}, {MFVideoFormat_NV12, 30}, {MFVideoFormat_YUY2, 60}, {MFVideoFormat_YUY2, 30}};
  IMFMediaType *types[_countof(offers)] = {};
  HRESULT hr = S_OK;
  for (size_t i = 0; i < _countof(offers) && SUCCEEDED(hr); i++) hr = make_type(offers[i].subtype, offers[i].fps, &types[i]);
  if (SUCCEEDED(hr)) hr = MFCreateStreamDescriptor(_index, _countof(types), types, _descriptor.put());
  winrt::com_ptr<IMFMediaTypeHandler> handler;
  if (SUCCEEDED(hr)) hr = _descriptor->GetMediaTypeHandler(handler.put());
  if (SUCCEEDED(hr)) hr = handler->SetCurrentMediaType(types[0]);
  for (IMFMediaType *t : types)
    if (t) t->Release();
  RETURN_IF_FAILED(hr);
  return S_OK;
}

HRESULT MediaStream::SetAllocator(IUnknown *allocator) {
  RETURN_HR_IF_NULL(E_POINTER, allocator);
  std::lock_guard<std::mutex> l(_lock);
  _allocator = nullptr;
  return allocator->QueryInterface(IID_PPV_ARGS(_allocator.put()));
}

HRESULT MediaStream::Start(IMFMediaType *type) {
  std::lock_guard<std::mutex> tl(_thread_lock);
  {
    std::lock_guard<std::mutex> l(_lock);
    RETURN_HR_IF(MF_E_SHUTDOWN, !_queue || !_descriptor);
    // Frame Server gives the stream its allocator (IMFSampleAllocatorControl). A program that uses the source
    // directly does not: one of its own then.
    if (!_allocator) RETURN_IF_FAILED(MFCreateVideoSampleAllocatorEx(IID_PPV_ARGS(_allocator.put())));
    winrt::com_ptr<IMFMediaType> current;
    if (type) {
      current.copy_from(type);
    } else {
      winrt::com_ptr<IMFMediaTypeHandler> handler;
      RETURN_IF_FAILED(_descriptor->GetMediaTypeHandler(handler.put()));
      RETURN_IF_FAILED(handler->GetCurrentMediaType(current.put()));
    }
    RETURN_IF_FAILED(current->GetGUID(MF_MT_SUBTYPE, &_format));
    UINT32 num = 0, den = 0;
    if (SUCCEEDED(MFGetAttributeRatio(current.get(), MF_MT_FRAME_RATE, &num, &den)) && num && den)
      _interval = std::clamp<LONGLONG>(10'000'000LL * den / num, 100'000, 1'000'000);
    log_line(L"stream start: %s, %lld us a picture", _format == MFVideoFormat_NV12 ? L"NV12" : L"YUY2", _interval / 10);
    RETURN_IF_FAILED(_allocator->InitializeSampleAllocator(10, current.get()));
    RETURN_IF_FAILED(_queue->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, nullptr));
    _state = MF_STREAM_STATE_RUNNING;
  }
  if (!_thread.joinable()) {
    {
      std::lock_guard<std::mutex> l(_work_lock);
      _quit = false;
    }
    _thread = std::thread([this] { run(); });
  }
  return S_OK;
}

void MediaStream::stop_thread() {
  std::lock_guard<std::mutex> tl(_thread_lock);
  if (!_thread.joinable()) return;
  {
    std::lock_guard<std::mutex> l(_work_lock);
    _quit = true;
    _tokens.clear();
  }
  _work.notify_all();
  _thread.join();
}

HRESULT MediaStream::Stop() {
  stop_thread();  // (before the lock: the thread takes it to deliver)
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_queue);
  if (_state == MF_STREAM_STATE_STOPPED) return S_OK;
  log_line(L"stream stop");
  if (_allocator) _allocator->UninitializeSampleAllocator();
  RETURN_IF_FAILED(_queue->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr));
  _state = MF_STREAM_STATE_STOPPED;
  return S_OK;
}

void MediaStream::Shutdown() {
  stop_thread();
  std::lock_guard<std::mutex> l(_lock);
  if (_queue) _queue->Shutdown();
  _queue = nullptr;
  _descriptor = nullptr;
  _source = nullptr;
  _allocator = nullptr;
  _state = MF_STREAM_STATE_STOPPED;
}

// One sample from a whole NV12 picture of the bus's size, in the format the stream was started with.
HRESULT MediaStream::deliver(const uint8_t *nv12, IUnknown *token) {
  winrt::com_ptr<IMFVideoSampleAllocatorEx> allocator;
  winrt::com_ptr<IMFMediaEventQueue> queue;
  GUID format;
  LONGLONG interval;
  {
    std::lock_guard<std::mutex> l(_lock);
    if (_state != MF_STREAM_STATE_RUNNING || !_allocator || !_queue) return MF_E_INVALIDREQUEST;
    allocator = _allocator;
    queue = _queue;
    format = _format;
    interval = _interval;
  }
  winrt::com_ptr<IMFSample> sample;
  HRESULT hr = allocator->AllocateSample(sample.put());
  if (FAILED(hr)) return hr;  // (all samples still out with the reader: this picture is skipped)
  RETURN_IF_FAILED(sample->SetSampleTime(MFGetSystemTime()));
  RETURN_IF_FAILED(sample->SetSampleDuration(interval));
  winrt::com_ptr<IMFMediaBuffer> buffer;
  RETURN_IF_FAILED(sample->GetBufferByIndex(0, buffer.put()));

  const bool yuy2 = format == MFVideoFormat_YUY2;
  const auto fill = [&](BYTE *top, LONG pitch) {
    if (yuy2) {
      nv12_to_yuy2(nv12, kWidth, kHeight, top, pitch);
      return;
    }
    for (UINT32 y = 0; y < kHeight; y++) memcpy(top + static_cast<ptrdiff_t>(y) * pitch, nv12 + y * kWidth, kWidth);
    BYTE *uv = top + static_cast<ptrdiff_t>(kHeight) * pitch;
    const uint8_t *src = nv12 + kWidth * kHeight;
    for (UINT32 y = 0; y < kHeight / 2; y++) memcpy(uv + static_cast<ptrdiff_t>(y) * pitch, src + y * kWidth, kWidth);
  };
  const DWORD need = yuy2 ? kWidth * kHeight * 2 : kWidth * kHeight * 3 / 2;
  winrt::com_ptr<IMF2DBuffer2> buffer2d;
  if (SUCCEEDED(buffer->QueryInterface(IID_PPV_ARGS(buffer2d.put())))) {
    BYTE *top = nullptr, *start = nullptr;
    LONG pitch = 0;
    DWORD length = 0;
    RETURN_IF_FAILED(buffer2d->Lock2DSize(MF2DBuffer_LockFlags_Write, &top, &pitch, &start, &length));
    const LONG least = static_cast<LONG>(yuy2 ? kWidth * 2 : kWidth);
    const bool fits = pitch >= least && static_cast<ULONGLONG>(pitch) * (yuy2 ? kHeight : kHeight * 3 / 2) <= length;
    if (fits) fill(top, pitch);
    buffer2d->Unlock2D();
    RETURN_HR_IF(E_UNEXPECTED, !fits);
    DWORD contiguous = 0;
    if (SUCCEEDED(buffer2d->GetContiguousLength(&contiguous))) buffer->SetCurrentLength(contiguous);
  } else {
    BYTE *data = nullptr;
    DWORD capacity = 0;
    RETURN_IF_FAILED(buffer->Lock(&data, &capacity, nullptr));
    const bool fits = capacity >= need;
    if (fits) fill(data, static_cast<LONG>(yuy2 ? kWidth * 2 : kWidth));
    buffer->Unlock();
    RETURN_HR_IF(E_UNEXPECTED, !fits);
    RETURN_IF_FAILED(buffer->SetCurrentLength(need));
  }
  if (token) RETURN_IF_FAILED(sample->SetUnknown(MFSampleExtension_Token, token));
  return queue->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.get());
}

void MediaStream::run() {
  SetThreadDescription(GetCurrentThread(), L"FPVCam stream");
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
  const bool period = timeBeginPeriod(1) == TIMERR_NOERROR;  // 1 ms waits

  FrameBus bus;
  ULONGLONG bus_tried = 0;
  std::vector<uint8_t> picture(kBusFrameBytes), card(kBusFrameBytes);
  draw_card_nv12(card.data(), kWidth, kHeight, L"FPVCam", L"Start the FPVCam app to see video here");
  bool have_picture = false;
  LONG64 seen = 0;      // bus pictures counted when `picture` was read
  LONGLONG last = 0;    // MFGetSystemTime() of the last sample
  ULONGLONG said = 0;   // last log line about failures
  unsigned failed = 0;

  for (;;) {
    winrt::com_ptr<IUnknown> token;
    {
      std::unique_lock<std::mutex> l(_work_lock);
      _work.wait(l, [&] { return _quit || !_tokens.empty(); });
      if (_quit) break;
      token = std::move(_tokens.front());
      _tokens.pop_front();
    }
    LONGLONG interval;
    {
      std::lock_guard<std::mutex> l(_lock);
      interval = _interval;
    }
    // The camera (this side) makes the bus, and makes it when first asked for a picture: only the process that
    // streams needs it.
    if (!bus.is_open() && GetTickCount64() - bus_tried >= 1000) {
      bus_tried = GetTickCount64();
      if (!bus.create()) log_line(L"frame bus: cannot create or open it, error %lu", GetLastError());
    }

    // When to answer: a new picture goes out as soon as nine tenths of a picture's time have passed since the
    // last sample (so a source a little faster than the camera's rate is not held back a whole picture); with
    // none, the last one is sent again when the time is up.
    bool quit = false, fresh = false;
    for (;;) {
      const LONGLONG since = MFGetSystemTime() - last;
      fresh = bus.is_open() && bus.writer_alive() && bus.frames() != seen;
      const LONGLONG due = fresh ? interval * 9 / 10 : interval;
      if (since >= due) break;
      const DWORD ms = static_cast<DWORD>(std::clamp<LONGLONG>((due - since) / 10'000, 1, 4));
      if (fresh || !bus.is_open())
        Sleep(ms);
      else
        bus.wait(ms);  // (several cameras may wait on the one event: never longer than 4 ms without a look)
      std::lock_guard<std::mutex> l(_work_lock);
      if (_quit) {
        quit = true;
        break;
      }
    }
    if (quit) break;

    if (bus.is_open() && bus.writer_alive()) {
      const LONG64 n = bus.read(picture.data());
      if (n) {
        seen = n;
        have_picture = true;
      }
    } else {
      have_picture = false;  // the app has gone (or not come yet): the card
    }
    const HRESULT hr = deliver(have_picture ? picture.data() : card.data(), token.get());
    // A new picture restarts the clock. A repeat keeps to the clock it was due by (unless that is long past), so
    // the rate holds on average whatever the waits above round to.
    const LONGLONG now = MFGetSystemTime();
    last = !fresh && now - last < interval * 2 ? last + interval : now;
    if (SUCCEEDED(hr)) {
      bus.note_sample();
    } else if (++failed, GetTickCount64() - said > 5000) {
      said = GetTickCount64();
      log_line(L"sample not delivered: 0x%08X (%u so far)", static_cast<unsigned>(hr), failed);
    }
  }
  if (period) timeEndPeriod(1);
}

// IMFMediaEventGenerator
STDMETHODIMP MediaStream::BeginGetEvent(IMFAsyncCallback *callback, IUnknown *state) {
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_queue);
  return _queue->BeginGetEvent(callback, state);
}

STDMETHODIMP MediaStream::EndGetEvent(IMFAsyncResult *result, IMFMediaEvent **event) {
  RETURN_HR_IF_NULL(E_POINTER, event);
  *event = nullptr;
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_queue);
  return _queue->EndGetEvent(result, event);
}

STDMETHODIMP MediaStream::GetEvent(DWORD flags, IMFMediaEvent **event) {
  RETURN_HR_IF_NULL(E_POINTER, event);
  *event = nullptr;
  winrt::com_ptr<IMFMediaEventQueue> queue;
  {
    std::lock_guard<std::mutex> l(_lock);
    RETURN_HR_IF(MF_E_SHUTDOWN, !_queue);
    queue = _queue;
  }
  return queue->GetEvent(flags, event);  // (may block: not under the lock)
}

STDMETHODIMP MediaStream::QueueEvent(MediaEventType type, REFGUID extended, HRESULT status, const PROPVARIANT *value) {
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_queue);
  return _queue->QueueEventParamVar(type, extended, status, value);
}

// IMFMediaStream
STDMETHODIMP MediaStream::GetMediaSource(IMFMediaSource **source) {
  RETURN_HR_IF_NULL(E_POINTER, source);
  *source = nullptr;
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_source);
  _source.copy_to(source);
  return S_OK;
}

STDMETHODIMP MediaStream::GetStreamDescriptor(IMFStreamDescriptor **descriptor) {
  RETURN_HR_IF_NULL(E_POINTER, descriptor);
  *descriptor = nullptr;
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_descriptor);
  _descriptor.copy_to(descriptor);
  return S_OK;
}

STDMETHODIMP MediaStream::RequestSample(IUnknown *token) {
  {
    std::lock_guard<std::mutex> l(_lock);
    RETURN_HR_IF(MF_E_SHUTDOWN, !_queue);
    RETURN_HR_IF(MF_E_INVALIDREQUEST, _state != MF_STREAM_STATE_RUNNING || !_allocator);
  }
  winrt::com_ptr<IUnknown> held;
  held.copy_from(token);
  {
    std::lock_guard<std::mutex> l(_work_lock);
    if (_quit) return MF_E_INVALIDREQUEST;
    _tokens.push_back(std::move(held));
  }
  _work.notify_one();
  return S_OK;
}

// IMFMediaStream2
STDMETHODIMP MediaStream::SetStreamState(MF_STREAM_STATE value) {
  MF_STREAM_STATE now;
  {
    std::lock_guard<std::mutex> l(_lock);
    now = _state;
  }
  if (now == value) return S_OK;
  switch (value) {
    case MF_STREAM_STATE_PAUSED: {
      std::lock_guard<std::mutex> l(_lock);
      RETURN_HR_IF(MF_E_INVALID_STATE_TRANSITION, _state != MF_STREAM_STATE_RUNNING);
      _state = value;
      return S_OK;
    }
    case MF_STREAM_STATE_RUNNING:
      if (now == MF_STREAM_STATE_PAUSED) {
        std::lock_guard<std::mutex> l(_lock);
        _state = value;
        return S_OK;
      }
      return Start(nullptr);
    case MF_STREAM_STATE_STOPPED:
      return Stop();
    default:
      return MF_E_INVALID_STATE_TRANSITION;
  }
}

STDMETHODIMP MediaStream::GetStreamState(MF_STREAM_STATE *value) {
  RETURN_HR_IF_NULL(E_POINTER, value);
  std::lock_guard<std::mutex> l(_lock);
  *value = _state;
  return S_OK;
}

// IKsControl: no camera controls
STDMETHODIMP_(NTSTATUS) MediaStream::KsProperty(PKSPROPERTY property, ULONG, LPVOID, ULONG, ULONG *returned) {
  RETURN_HR_IF_NULL(E_POINTER, property);
  RETURN_HR_IF_NULL(E_POINTER, returned);
  return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

STDMETHODIMP_(NTSTATUS) MediaStream::KsMethod(PKSMETHOD method, ULONG, LPVOID, ULONG, ULONG *returned) {
  RETURN_HR_IF_NULL(E_POINTER, method);
  RETURN_HR_IF_NULL(E_POINTER, returned);
  return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

STDMETHODIMP_(NTSTATUS) MediaStream::KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG *returned) {
  RETURN_HR_IF_NULL(E_POINTER, returned);
  return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

}  // namespace fpvcam
