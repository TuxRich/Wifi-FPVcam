// FPVCam virtual camera source: the activator Windows asks for by CLSID, and the DLL's COM entry points.
//
// The DLL is loaded by the Frame Server service (Local Service), the Frame Server Monitor (Local System), the
// program that makes the camera (FPVCam.exe) and programs that open it. Hence registration under
// HKEY_LOCAL_MACHINE (regsvr32 as administrator; the installer does it) and a home outside any user's profile.
// SPDX-License-Identifier: GPL-2.0-only
#include "pch.h"

#include "attributes.h"
#include "media_source.h"

namespace fpvcam {
namespace {

HMODULE g_module = nullptr;

struct Activator : winrt::implements<Activator, BaseAttributes<IMFActivate>> {
  HRESULT Initialize() {
    _source = winrt::make_self<MediaSource>();
    RETURN_IF_FAILED(SetUINT32(MF_VIRTUALCAMERA_PROVIDE_ASSOCIATED_CAMERA_SOURCES, 1));
    RETURN_IF_FAILED(SetGUID(MFT_TRANSFORM_CLSID_Attribute, kSourceClsid));
    RETURN_IF_FAILED(_source->Initialize(this));
    return S_OK;
  }

  // IMFActivate
  STDMETHODIMP ActivateObject(REFIID riid, void **object) override {
    RETURN_HR_IF_NULL(E_POINTER, object);
    *object = nullptr;
    RETURN_HR_IF(MF_E_SHUTDOWN, !_source);
    return _source->QueryInterface(riid, object);
  }
  STDMETHODIMP ShutdownObject() override { return S_OK; }
  STDMETHODIMP DetachObject() override {
    _source = nullptr;
    return S_OK;
  }

 private:
  winrt::com_ptr<MediaSource> _source;
};

struct ClassFactory : winrt::implements<ClassFactory, IClassFactory> {
  STDMETHODIMP CreateInstance(IUnknown *outer, REFIID riid, void **object) noexcept override {
    RETURN_HR_IF_NULL(E_POINTER, object);
    *object = nullptr;
    RETURN_HR_IF(CLASS_E_NOAGGREGATION, outer != nullptr);
    try {
      auto activator = winrt::make_self<Activator>();
      RETURN_IF_FAILED(activator->Initialize());
      return activator->QueryInterface(riid, object);
    } catch (...) {
      const HRESULT hr = winrt::to_hresult();
      log_line(L"activator: 0x%08X", static_cast<unsigned>(hr));
      return hr;
    }
  }
  STDMETHODIMP LockServer(BOOL) noexcept override { return S_OK; }
};

std::wstring clsid_key() { return std::wstring(L"Software\\Classes\\CLSID\\") + kSourceClsidText; }

LSTATUS set_string(HKEY key, const wchar_t *name, const std::wstring &value) {
  return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE *>(value.c_str()),
                        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
}

}  // namespace
}  // namespace fpvcam

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    fpvcam::g_module = module;
    DisableThreadLibraryCalls(module);
  }
  return TRUE;
}

STDAPI DllCanUnloadNow() {
  if (winrt::get_module_lock()) return S_FALSE;
  winrt::clear_factory_cache();
  return S_OK;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, LPVOID *object) {
  RETURN_HR_IF_NULL(E_POINTER, object);
  *object = nullptr;
  if (clsid != fpvcam::kSourceClsid) return CLASS_E_CLASSNOTAVAILABLE;
  try {
    wchar_t exe[MAX_PATH] = L"?";
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    fpvcam::log_line(L"loaded by %s", exe);
    return winrt::make_self<fpvcam::ClassFactory>()->QueryInterface(riid, object);
  } catch (...) {
    return winrt::to_hresult();
  }
}

// Under HKEY_LOCAL_MACHINE: the Frame Server service does not see a user's own classes.
STDAPI DllRegisterServer() {
  wchar_t path[MAX_PATH];
  const DWORD n = GetModuleFileNameW(fpvcam::g_module, path, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
  HKEY key = nullptr;
  LSTATUS rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, fpvcam::clsid_key().c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key,
                               nullptr);
  if (rc == ERROR_SUCCESS) {
    rc = fpvcam::set_string(key, nullptr, L"FPVCam virtual camera source");
    RegCloseKey(key);
  }
  if (rc == ERROR_SUCCESS)
    rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, (fpvcam::clsid_key() + L"\\InprocServer32").c_str(), 0, nullptr, 0, KEY_WRITE,
                         nullptr, &key, nullptr);
  if (rc == ERROR_SUCCESS) {
    rc = fpvcam::set_string(key, nullptr, path);
    if (rc == ERROR_SUCCESS) rc = fpvcam::set_string(key, L"ThreadingModel", L"Both");
    RegCloseKey(key);
  }
  return HRESULT_FROM_WIN32(rc);
}

STDAPI DllUnregisterServer() {
  const LSTATUS rc = RegDeleteTreeW(HKEY_LOCAL_MACHINE, fpvcam::clsid_key().c_str());
  return rc == ERROR_FILE_NOT_FOUND ? S_OK : HRESULT_FROM_WIN32(rc);
}
