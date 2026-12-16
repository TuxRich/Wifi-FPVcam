// FPVCam virtual camera source: the camera's one video stream.
//
// Offers NV12 and YUY2 at 1280x720, 60 and 30 pictures a second. A thread of its own answers each sample request
// with the newest picture on the frame bus (common/framebus.h): at once when a new one has come and the last
// sample is long enough ago, else the last one again when a picture's time is up. With FPVCam.exe not running it
// serves a card saying so.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "attributes.h"

namespace fpvcam {

struct MediaStream : winrt::implements<MediaStream, BaseAttributes<IMFAttributes>, IMFMediaStream2, IKsControl> {
  // IMFMediaEventGenerator
  STDMETHODIMP BeginGetEvent(IMFAsyncCallback *callback, IUnknown *state) override;
  STDMETHODIMP EndGetEvent(IMFAsyncResult *result, IMFMediaEvent **event) override;
  STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent **event) override;
  STDMETHODIMP QueueEvent(MediaEventType type, REFGUID extended, HRESULT status, const PROPVARIANT *value) override;

  // IMFMediaStream
  STDMETHODIMP GetMediaSource(IMFMediaSource **source) override;
  STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor **descriptor) override;
  STDMETHODIMP RequestSample(IUnknown *token) override;

  // IMFMediaStream2
  STDMETHODIMP SetStreamState(MF_STREAM_STATE value) override;
  STDMETHODIMP GetStreamState(MF_STREAM_STATE *value) override;

  // IKsControl
  STDMETHODIMP_(NTSTATUS) KsProperty(PKSPROPERTY property, ULONG length, LPVOID data, ULONG data_length,
                                     ULONG *returned) override;
  STDMETHODIMP_(NTSTATUS) KsMethod(PKSMETHOD method, ULONG length, LPVOID data, ULONG data_length,
                                   ULONG *returned) override;
  STDMETHODIMP_(NTSTATUS) KsEvent(PKSEVENT event, ULONG length, LPVOID data, ULONG data_length,
                                  ULONG *returned) override;

  ~MediaStream();

  HRESULT Initialize(IMFMediaSource *source, int index);
  HRESULT SetAllocator(IUnknown *allocator);
  HRESULT Start(IMFMediaType *type);  // nullptr: the stream descriptor's current type
  HRESULT Stop();
  void Shutdown();

 private:
  void run();                                            // the delivery thread
  HRESULT deliver(const uint8_t *nv12, IUnknown *token);  // one sample, from a whole NV12 picture
  void stop_thread();

  std::mutex _lock;  // everything below, but for the thread's own queue
  MF_STREAM_STATE _state = MF_STREAM_STATE_STOPPED;
  GUID _format = GUID_NULL;         // subtype of the samples to make
  LONGLONG _interval = 166667;      // a picture's time, 100 ns units
  winrt::com_ptr<IMFStreamDescriptor> _descriptor;
  winrt::com_ptr<IMFMediaEventQueue> _queue;
  winrt::com_ptr<IMFMediaSource> _source;
  winrt::com_ptr<IMFVideoSampleAllocatorEx> _allocator;
  int _index = 0;

  std::mutex _thread_lock;  // start and stop of the thread, one at a time
  std::thread _thread;
  std::mutex _work_lock;  // _tokens, _quit
  std::condition_variable _work;
  std::deque<winrt::com_ptr<IUnknown>> _tokens;  // sample requests not answered yet (a token may be null)
  bool _quit = false;
};

}  // namespace fpvcam
