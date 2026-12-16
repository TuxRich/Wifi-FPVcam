// FPVCam virtual camera source: the media source Windows' Frame Server loads for the camera made with
// MFCreateVirtualCamera. One video stream (media_stream.h). The structure follows smourier/VCamSample (MIT).
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "attributes.h"
#include "media_stream.h"

namespace fpvcam {

struct MediaSource : winrt::implements<MediaSource, BaseAttributes<IMFAttributes>, IMFMediaSourceEx, IMFGetService,
                                       IKsControl, IMFSampleAllocatorControl> {
  // IMFMediaEventGenerator
  STDMETHODIMP BeginGetEvent(IMFAsyncCallback *callback, IUnknown *state) override;
  STDMETHODIMP EndGetEvent(IMFAsyncResult *result, IMFMediaEvent **event) override;
  STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent **event) override;
  STDMETHODIMP QueueEvent(MediaEventType type, REFGUID extended, HRESULT status, const PROPVARIANT *value) override;

  // IMFMediaSource
  STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor **descriptor) override;
  STDMETHODIMP GetCharacteristics(DWORD *characteristics) override;
  STDMETHODIMP Pause() override;
  STDMETHODIMP Shutdown() override;
  STDMETHODIMP Start(IMFPresentationDescriptor *descriptor, const GUID *time_format, const PROPVARIANT *position) override;
  STDMETHODIMP Stop() override;

  // IMFMediaSourceEx
  STDMETHODIMP GetSourceAttributes(IMFAttributes **attributes) override;
  STDMETHODIMP GetStreamAttributes(DWORD stream, IMFAttributes **attributes) override;
  STDMETHODIMP SetD3DManager(IUnknown *manager) override;

  // IMFGetService
  STDMETHODIMP GetService(REFGUID service, REFIID riid, LPVOID *object) override;

  // IKsControl
  STDMETHODIMP_(NTSTATUS) KsProperty(PKSPROPERTY property, ULONG length, LPVOID data, ULONG data_length,
                                     ULONG *returned) override;
  STDMETHODIMP_(NTSTATUS) KsMethod(PKSMETHOD method, ULONG length, LPVOID data, ULONG data_length,
                                   ULONG *returned) override;
  STDMETHODIMP_(NTSTATUS) KsEvent(PKSEVENT event, ULONG length, LPVOID data, ULONG data_length,
                                  ULONG *returned) override;

  // IMFSampleAllocatorControl
  STDMETHODIMP SetDefaultAllocator(DWORD output_stream, IUnknown *allocator) override;
  STDMETHODIMP GetAllocatorUsage(DWORD output_stream, DWORD *input_stream, MFSampleAllocatorUsage *usage) override;

  HRESULT Initialize(IMFAttributes *attributes);

 private:
  std::mutex _lock;
  winrt::com_ptr<MediaStream> _stream;
  winrt::com_ptr<IMFMediaEventQueue> _queue;
  winrt::com_ptr<IMFPresentationDescriptor> _descriptor;
};

}  // namespace fpvcam
