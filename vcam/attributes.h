// FPVCam virtual camera source: IMFAttributes on top of a store made by MFCreateAttributes, for the classes whose
// interface derives from it (the activator's IMFActivate) or that must be attributes themselves (source, stream).
// The pattern is from smourier/VCamSample (MIT).
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

namespace fpvcam {

template <class IFACE = IMFAttributes>
struct BaseAttributes : public IFACE {
 protected:
  winrt::com_ptr<IMFAttributes> _attributes;

  BaseAttributes() { winrt::check_hresult(MFCreateAttributes(_attributes.put(), 0)); }

 public:
  STDMETHODIMP GetItem(REFGUID key, PROPVARIANT *value) override { return _attributes->GetItem(key, value); }
  STDMETHODIMP GetItemType(REFGUID key, MF_ATTRIBUTE_TYPE *type) override { return _attributes->GetItemType(key, type); }
  STDMETHODIMP CompareItem(REFGUID key, REFPROPVARIANT value, BOOL *result) override {
    return _attributes->CompareItem(key, value, result);
  }
  STDMETHODIMP Compare(IMFAttributes *theirs, MF_ATTRIBUTES_MATCH_TYPE type, BOOL *result) override {
    return _attributes->Compare(theirs, type, result);
  }
  STDMETHODIMP GetUINT32(REFGUID key, UINT32 *value) override { return _attributes->GetUINT32(key, value); }
  STDMETHODIMP GetUINT64(REFGUID key, UINT64 *value) override { return _attributes->GetUINT64(key, value); }
  STDMETHODIMP GetDouble(REFGUID key, double *value) override { return _attributes->GetDouble(key, value); }
  STDMETHODIMP GetGUID(REFGUID key, GUID *value) override { return _attributes->GetGUID(key, value); }
  STDMETHODIMP GetStringLength(REFGUID key, UINT32 *length) override { return _attributes->GetStringLength(key, length); }
  STDMETHODIMP GetString(REFGUID key, LPWSTR value, UINT32 size, UINT32 *length) override {
    return _attributes->GetString(key, value, size, length);
  }
  STDMETHODIMP GetAllocatedString(REFGUID key, LPWSTR *value, UINT32 *length) override {
    return _attributes->GetAllocatedString(key, value, length);
  }
  STDMETHODIMP GetBlobSize(REFGUID key, UINT32 *size) override { return _attributes->GetBlobSize(key, size); }
  STDMETHODIMP GetBlob(REFGUID key, UINT8 *buf, UINT32 size, UINT32 *got) override {
    return _attributes->GetBlob(key, buf, size, got);
  }
  STDMETHODIMP GetAllocatedBlob(REFGUID key, UINT8 **buf, UINT32 *size) override {
    return _attributes->GetAllocatedBlob(key, buf, size);
  }
  STDMETHODIMP GetUnknown(REFGUID key, REFIID riid, LPVOID *ppv) override { return _attributes->GetUnknown(key, riid, ppv); }
  STDMETHODIMP SetItem(REFGUID key, REFPROPVARIANT value) override { return _attributes->SetItem(key, value); }
  STDMETHODIMP DeleteItem(REFGUID key) override { return _attributes->DeleteItem(key); }
  STDMETHODIMP DeleteAllItems() override { return _attributes->DeleteAllItems(); }
  STDMETHODIMP SetUINT32(REFGUID key, UINT32 value) override { return _attributes->SetUINT32(key, value); }
  STDMETHODIMP SetUINT64(REFGUID key, UINT64 value) override { return _attributes->SetUINT64(key, value); }
  STDMETHODIMP SetDouble(REFGUID key, double value) override { return _attributes->SetDouble(key, value); }
  STDMETHODIMP SetGUID(REFGUID key, REFGUID value) override { return _attributes->SetGUID(key, value); }
  STDMETHODIMP SetString(REFGUID key, LPCWSTR value) override { return _attributes->SetString(key, value); }
  STDMETHODIMP SetBlob(REFGUID key, const UINT8 *buf, UINT32 size) override { return _attributes->SetBlob(key, buf, size); }
  STDMETHODIMP SetUnknown(REFGUID key, IUnknown *value) override { return _attributes->SetUnknown(key, value); }
  STDMETHODIMP LockStore() override { return _attributes->LockStore(); }
  STDMETHODIMP UnlockStore() override { return _attributes->UnlockStore(); }
  STDMETHODIMP GetCount(UINT32 *count) override { return _attributes->GetCount(count); }
  STDMETHODIMP GetItemByIndex(UINT32 index, GUID *key, PROPVARIANT *value) override {
    return _attributes->GetItemByIndex(index, key, value);
  }
  STDMETHODIMP CopyAllItems(IMFAttributes *dest) override { return _attributes->CopyAllItems(dest); }
};

}  // namespace fpvcam

// winrt::implements answers QueryInterface only for the exact interfaces it is given; these add their bases.
namespace winrt {
template <>
inline bool is_guid_of<fpvcam::BaseAttributes<IMFAttributes>>(guid const &id) noexcept {
  return id == guid_of<IMFAttributes>();
}
template <>
inline bool is_guid_of<fpvcam::BaseAttributes<IMFActivate>>(guid const &id) noexcept {
  return id == guid_of<IMFActivate>() || id == guid_of<IMFAttributes>();
}
}  // namespace winrt
