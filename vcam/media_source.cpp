// SPDX-License-Identifier: GPL-2.0-only
#include "pch.h"

#include "media_source.h"

namespace fpvcam {

HRESULT MediaSource::Initialize(IMFAttributes *attributes) {
  if (attributes) RETURN_IF_FAILED(attributes->CopyAllItems(this));

  // Camera profiles, as Frame Server expects of a camera: the 30 fps types for ordinary use, 60 fps as the
  // high frame rate profile.
  winrt::com_ptr<IMFSensorProfileCollection> collection;
  RETURN_IF_FAILED(MFCreateSensorProfileCollection(collection.put()));
  const DWORD stream_id = 0;
  winrt::com_ptr<IMFSensorProfile> profile;
  RETURN_IF_FAILED(MFCreateSensorProfile(KSCAMERAPROFILE_Legacy, 0, nullptr, profile.put()));
  RETURN_IF_FAILED(profile->AddProfileFilter(stream_id, L"((RES==;FRT<=30,1;SUT==))"));
  RETURN_IF_FAILED(collection->AddProfile(profile.get()));
  profile = nullptr;
  RETURN_IF_FAILED(MFCreateSensorProfile(KSCAMERAPROFILE_HighFrameRate, 0, nullptr, profile.put()));
  RETURN_IF_FAILED(profile->AddProfileFilter(stream_id, L"((RES==;FRT>=60,1;SUT==))"));
  RETURN_IF_FAILED(collection->AddProfile(profile.get()));
  RETURN_IF_FAILED(SetUnknown(MF_DEVICEMFT_SENSORPROFILE_COLLECTION, collection.get()));

  _stream = winrt::make_self<MediaStream>();
  RETURN_IF_FAILED(_stream->Initialize(this, 0));
  winrt::com_ptr<IMFStreamDescriptor> stream_descriptor;
  RETURN_IF_FAILED(_stream->GetStreamDescriptor(stream_descriptor.put()));
  IMFStreamDescriptor *descriptors[] = {stream_descriptor.get()};
  RETURN_IF_FAILED(MFCreatePresentationDescriptor(1, descriptors, _descriptor.put()));
  RETURN_IF_FAILED(MFCreateEventQueue(_queue.put()));
  return S_OK;
}

// IMFMediaEventGenerator
STDMETHODIMP MediaSource::BeginGetEvent(IMFAsyncCallback *callback, IUnknown *state) {
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_queue);
  return _queue->BeginGetEvent(callback, state);
}

STDMETHODIMP MediaSource::EndGetEvent(IMFAsyncResult *result, IMFMediaEvent **event) {
  RETURN_HR_IF_NULL(E_POINTER, event);
  *event = nullptr;
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_queue);
  return _queue->EndGetEvent(result, event);
}

STDMETHODIMP MediaSource::GetEvent(DWORD flags, IMFMediaEvent **event) {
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

STDMETHODIMP MediaSource::QueueEvent(MediaEventType type, REFGUID extended, HRESULT status, const PROPVARIANT *value) {
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_queue);
  return _queue->QueueEventParamVar(type, extended, status, value);
}

// IMFMediaSource
STDMETHODIMP MediaSource::CreatePresentationDescriptor(IMFPresentationDescriptor **descriptor) {
  RETURN_HR_IF_NULL(E_POINTER, descriptor);
  *descriptor = nullptr;
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_descriptor);
  return _descriptor->Clone(descriptor);
}

STDMETHODIMP MediaSource::GetCharacteristics(DWORD *characteristics) {
  RETURN_HR_IF_NULL(E_POINTER, characteristics);
  *characteristics = MFMEDIASOURCE_IS_LIVE;
  return S_OK;
}

STDMETHODIMP MediaSource::Pause() { return MF_E_INVALID_STATE_TRANSITION; }

STDMETHODIMP MediaSource::Shutdown() {
  log_line(L"source shutdown");
  winrt::com_ptr<MediaStream> stream;
  {
    std::lock_guard<std::mutex> l(_lock);
    if (_queue) _queue->Shutdown();
    _queue = nullptr;
    _descriptor = nullptr;
    stream = std::move(_stream);
    _stream = nullptr;
    _attributes = nullptr;
  }
  if (stream) stream->Shutdown();
  return S_OK;
}

STDMETHODIMP MediaSource::Start(IMFPresentationDescriptor *descriptor, const GUID *time_format,
                                const PROPVARIANT *position) {
  RETURN_HR_IF_NULL(E_POINTER, descriptor);
  RETURN_HR_IF_NULL(E_POINTER, position);
  RETURN_HR_IF(E_INVALIDARG, time_format && *time_format != GUID_NULL);
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_queue || !_descriptor || !_stream);

  DWORD count = 0;
  RETURN_IF_FAILED(descriptor->GetStreamDescriptorCount(&count));
  RETURN_HR_IF(E_INVALIDARG, count != 1);
  BOOL wanted = FALSE;
  winrt::com_ptr<IMFStreamDescriptor> theirs;
  RETURN_IF_FAILED(descriptor->GetStreamDescriptorByIndex(0, &wanted, theirs.put()));

  MF_STREAM_STATE state = MF_STREAM_STATE_STOPPED;
  RETURN_IF_FAILED(_stream->GetStreamState(&state));
  const bool running = state != MF_STREAM_STATE_STOPPED;
  if (wanted && !running) {
    RETURN_IF_FAILED(_descriptor->SelectStream(0));
    RETURN_IF_FAILED(_queue->QueueEventParamUnk(MENewStream, GUID_NULL, S_OK, _stream.as<::IUnknown>().get()));
    winrt::com_ptr<IMFMediaTypeHandler> handler;
    winrt::com_ptr<IMFMediaType> type;
    RETURN_IF_FAILED(theirs->GetMediaTypeHandler(handler.put()));
    RETURN_IF_FAILED(handler->GetCurrentMediaType(type.put()));
    RETURN_IF_FAILED(_stream->Start(type.get()));
  } else if (!wanted && running) {
    RETURN_IF_FAILED(_descriptor->DeselectStream(0));
    RETURN_IF_FAILED(_stream->Stop());
  }

  PROPVARIANT time;
  RETURN_IF_FAILED(InitPropVariantFromInt64(MFGetSystemTime(), &time));
  const HRESULT hr = _queue->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &time);
  PropVariantClear(&time);
  RETURN_IF_FAILED(hr);
  return S_OK;
}

STDMETHODIMP MediaSource::Stop() {
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_queue || !_descriptor || !_stream);
  RETURN_IF_FAILED(_stream->Stop());
  RETURN_IF_FAILED(_descriptor->DeselectStream(0));
  PROPVARIANT time;
  RETURN_IF_FAILED(InitPropVariantFromInt64(MFGetSystemTime(), &time));
  const HRESULT hr = _queue->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, &time);
  PropVariantClear(&time);
  RETURN_IF_FAILED(hr);
  return S_OK;
}

// IMFMediaSourceEx
STDMETHODIMP MediaSource::GetSourceAttributes(IMFAttributes **attributes) {
  RETURN_HR_IF_NULL(E_POINTER, attributes);
  return QueryInterface(IID_PPV_ARGS(attributes));
}

STDMETHODIMP MediaSource::GetStreamAttributes(DWORD stream, IMFAttributes **attributes) {
  RETURN_HR_IF_NULL(E_POINTER, attributes);
  *attributes = nullptr;
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_stream);
  RETURN_HR_IF(MF_E_INVALIDSTREAMNUMBER, stream != 0);
  return _stream->QueryInterface(IID_PPV_ARGS(attributes));
}

// The pictures come from the CPU (the frame bus), so the samples stay in system memory: nothing to do with the
// Direct3D device a reader offers.
STDMETHODIMP MediaSource::SetD3DManager(IUnknown *) { return S_OK; }

// IMFGetService
STDMETHODIMP MediaSource::GetService(REFGUID, REFIID, LPVOID *object) {
  RETURN_HR_IF_NULL(E_POINTER, object);
  *object = nullptr;
  return MF_E_UNSUPPORTED_SERVICE;
}

// IKsControl: no camera controls
STDMETHODIMP_(NTSTATUS) MediaSource::KsProperty(PKSPROPERTY property, ULONG, LPVOID, ULONG, ULONG *returned) {
  RETURN_HR_IF_NULL(E_POINTER, property);
  RETURN_HR_IF_NULL(E_POINTER, returned);
  return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

STDMETHODIMP_(NTSTATUS) MediaSource::KsMethod(PKSMETHOD method, ULONG, LPVOID, ULONG, ULONG *returned) {
  RETURN_HR_IF_NULL(E_POINTER, method);
  RETURN_HR_IF_NULL(E_POINTER, returned);
  return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

STDMETHODIMP_(NTSTATUS) MediaSource::KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG *returned) {
  RETURN_HR_IF_NULL(E_POINTER, returned);
  return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

// IMFSampleAllocatorControl
STDMETHODIMP MediaSource::SetDefaultAllocator(DWORD output_stream, IUnknown *allocator) {
  RETURN_HR_IF_NULL(E_POINTER, allocator);
  std::lock_guard<std::mutex> l(_lock);
  RETURN_HR_IF(MF_E_SHUTDOWN, !_stream);
  RETURN_HR_IF(MF_E_INVALIDSTREAMNUMBER, output_stream != 0);
  return _stream->SetAllocator(allocator);
}

STDMETHODIMP MediaSource::GetAllocatorUsage(DWORD output_stream, DWORD *input_stream, MFSampleAllocatorUsage *usage) {
  RETURN_HR_IF_NULL(E_POINTER, input_stream);
  RETURN_HR_IF_NULL(E_POINTER, usage);
  RETURN_HR_IF(MF_E_INVALIDSTREAMNUMBER, output_stream != 0);
  *input_stream = output_stream;
  *usage = MFSampleAllocatorUsage_UsesProvidedAllocator;
  return S_OK;
}

}  // namespace fpvcam
