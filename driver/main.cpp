// FPVCamDriver: puts Windows' WinUSB driver on a supported Wi-Fi adapter, or takes it off again.
//
//   FPVCamDriver install --vid 0BDA --pid B812 [--instance "USB\VID_0BDA&PID_B812\123456"]
//   FPVCamDriver restore --vid 0BDA --pid B812 [--instance "..."]
//
// install is what Zadig does, with Zadig's own library (libwdi): a driver package for the adapter that names
// Windows' WinUSB driver is made, signed with a certificate created for it on the spot, and installed.
// restore removes that package again (pnputil), so that Windows goes back to the adapter's Wi-Fi driver, and
// removes the certificate.
//
// The program runs elevated (its manifest asks for administrator rights) and is started by FPVCam.exe, which is
// not: so it takes nothing on trust. It acts only on the USB ids FPVCam supports, removes only driver packages
// that libwdi made, and answers with an exit code (common/driver_codes.h). A log of the last run is left in
// the elevated user's temporary folder (FPVCamDriver.log).
//
// This file is under the GPL version 2 or (at your option) any later version, so that it can be combined with
// libwdi (LGPL-3).
// SPDX-License-Identifier: GPL-2.0-or-later
#include <windows.h>
#include <cfgmgr32.h>
#include <commctrl.h>
#include <initguid.h>
#include <devpkey.h>
#include <setupapi.h>
#include <shellapi.h>
#include <wincrypt.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

extern "C" {
#include "libwdi.h"
}

#include "../common/adapters.h"
#include "../common/driver_codes.h"

namespace {

using namespace fpvcam;

constexpr UINT kMsgDone = WM_APP + 1;  // wparam: the exit code
constexpr UINT kMsgLog = WM_APP + 2;   // libwdi has a log line to read
constexpr UINT kMsgStep = WM_APP + 3;  // lparam: text for the window (a string literal)

HWND g_window = nullptr, g_text = nullptr;
FILE *g_log = nullptr;
CRITICAL_SECTION g_log_lock;

struct Job {
  bool install = true;
  uint16_t vid = 0, pid = 0;
  std::wstring instance;  // may be empty: the first adapter with these ids
};

void logf(const wchar_t *format, ...) {
  wchar_t text[1500];
  va_list args;
  va_start(args, format);
  _vsnwprintf_s(text, _countof(text), _TRUNCATE, format, args);
  va_end(args);
  SYSTEMTIME t;
  GetLocalTime(&t);
  EnterCriticalSection(&g_log_lock);
  if (g_log) {
    fwprintf(g_log, L"%02d:%02d:%02d.%03d %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, text);
    fflush(g_log);
  }
  LeaveCriticalSection(&g_log_lock);
  OutputDebugStringW(text);
  OutputDebugStringW(L"\n");
#ifdef FPVCAM_DRIVER_PROBE
  wprintf(L"%s\n", text);
#endif
}

std::wstring widen(const char *utf8) {
  if (!utf8 || !*utf8) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
  std::wstring out(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
  if (n > 1) MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out.data(), n);
  return out;
}

std::string narrow(const std::wstring &wide) {
  if (wide.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr);
  return out;
}

void step(const wchar_t *text) {
  logf(L"%s", text);
  if (g_window) PostMessageW(g_window, kMsgStep, 0, reinterpret_cast<LPARAM>(text));
}

bool elevated() {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
  TOKEN_ELEVATION e{};
  DWORD size = 0;
  const bool ok = GetTokenInformation(token, TokenElevation, &e, sizeof e, &size) && e.TokenIsElevated;
  CloseHandle(token);
  return ok;
}

std::wstring temp_dir() {
  wchar_t tmp[MAX_PATH];
  const DWORD n = GetTempPathW(MAX_PATH, tmp);
  return n && n < MAX_PATH ? std::wstring(tmp) : L".\\";
}

// ---- what Windows has for the adapter --------------------------------------------------------------------------

struct Found {
  bool present = false;
  std::wstring instance, service, inf, provider;
};

std::wstring dev_string(HDEVINFO set, SP_DEVINFO_DATA &dev, const DEVPROPKEY &key) {
  wchar_t buf[512];
  DEVPROPTYPE type = 0;
  if (!SetupDiGetDevicePropertyW(set, &dev, &key, &type, reinterpret_cast<BYTE *>(buf), sizeof buf - 2, nullptr, 0)) return {};
  if (type != DEVPROP_TYPE_STRING) return {};
  buf[_countof(buf) - 1] = 0;
  return buf;
}

// The adapter the job names, as plugged in now: by its instance id if one was given, else the first with the ids.
Found find_device(const Job &job) {
  Found found;
  const HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
  if (set == INVALID_HANDLE_VALUE) return found;
  wchar_t prefix[40];
  swprintf_s(prefix, L"USB\\VID_%04X&PID_%04X\\", job.vid, job.pid);
  SP_DEVINFO_DATA dev{};
  dev.cbSize = sizeof dev;
  for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &dev); i++) {
    wchar_t id[512];
    if (!SetupDiGetDeviceInstanceIdW(set, &dev, id, _countof(id), nullptr)) continue;
    if (_wcsnicmp(id, prefix, wcslen(prefix)) != 0) continue;
    if (!job.instance.empty() && _wcsicmp(id, job.instance.c_str()) != 0) continue;
    found.present = true;
    found.instance = id;
    wchar_t service[128] = L"";
    SetupDiGetDeviceRegistryPropertyW(set, &dev, SPDRP_SERVICE, nullptr, reinterpret_cast<BYTE *>(service),
                                      sizeof service - 2, nullptr);
    found.service = service;
    found.inf = dev_string(set, dev, DEVPKEY_Device_DriverInfPath);
    found.provider = dev_string(set, dev, DEVPKEY_Device_DriverProvider);
    break;
  }
  SetupDiDestroyDeviceInfoList(set);
  return found;
}

bool is_winusb(const Found &f) { return _wcsicmp(f.service.c_str(), L"WINUSB") == 0; }

// oem12.inf: a driver package someone added to this PC (never one that came with Windows).
bool is_oem_inf(const std::wstring &inf) {
  if (inf.size() < 8 || _wcsnicmp(inf.c_str(), L"oem", 3) != 0) return false;
  size_t i = 3;
  while (i < inf.size() && iswdigit(inf[i])) i++;
  return i > 3 && _wcsicmp(inf.c_str() + i, L".inf") == 0;
}

// ---- install ---------------------------------------------------------------------------------------------------

void delete_tree(const std::wstring &dir) {
  WIN32_FIND_DATAW fd;
  const HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &fd);
  if (find != INVALID_HANDLE_VALUE) {
    do {
      if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
      const std::wstring path = dir + L"\\" + fd.cFileName;
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;  // (never followed)
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) delete_tree(path);
      else DeleteFileW(path.c_str());
    } while (FindNextFileW(find, &fd));
    FindClose(find);
  }
  RemoveDirectoryW(dir.c_str());
}

int install(const Job &job) {
  const Found before = find_device(job);
  if (!before.present) return kDriverNoDevice;
  logf(L"device %s: service \"%s\", inf %s, provider \"%s\"", before.instance.c_str(), before.service.c_str(),
       before.inf.c_str(), before.provider.c_str());
  if (is_winusb(before)) {
    logf(L"already on WinUSB: nothing to do");
    return kDriverOk;
  }

  step(L"Looking for the adapter");
  wdi_options_create_list list_options{};
  list_options.list_all = TRUE;  // also devices that have a driver (ours has its Wi-Fi one)
  list_options.list_hubs = FALSE;
  list_options.trim_whitespaces = TRUE;
  wdi_device_info *list = nullptr;
  int r = wdi_create_list(&list, &list_options);
  if (r != WDI_SUCCESS) {
    logf(L"wdi_create_list: %s", widen(wdi_strerror(r)).c_str());
    return r == WDI_ERROR_NO_DEVICE ? kDriverNoDevice : kDriverPrepareFailed;
  }
  wdi_device_info *device = nullptr;
  for (wdi_device_info *d = list; d; d = d->next) {
    if (d->vid != job.vid || d->pid != job.pid || d->is_composite) continue;
    if (d->device_id && _wcsicmp(widen(d->device_id).c_str(), before.instance.c_str()) != 0) continue;
    device = d;
    break;
  }
  if (!device) {
    logf(L"the adapter is not in libwdi's list");
    wdi_destroy_list(list);
    return kDriverNoDevice;
  }
  logf(L"libwdi device: \"%s\" %04X:%04X driver \"%s\" id %s", widen(device->desc).c_str(), device->vid, device->pid,
       widen(device->driver).c_str(), widen(device->device_id).c_str());

  // The driver package is made in a folder of its own in the elevated user's temporary folder.
  const std::wstring dir = temp_dir() + L"FPVCamDriver.pkg";
  delete_tree(dir);
  const std::string dir8 = narrow(dir);
  const char inf_name[] = "fpvcam_winusb.inf";

  step(L"Preparing the WinUSB driver");
  wdi_options_prepare_driver prepare{};
  prepare.driver_type = WDI_WINUSB;
  r = wdi_prepare_driver(device, dir8.c_str(), inf_name, &prepare);
  if (r != WDI_SUCCESS) {
    logf(L"wdi_prepare_driver: %s", widen(wdi_strerror(r)).c_str());
    wdi_destroy_list(list);
    delete_tree(dir);
    return kDriverPrepareFailed;
  }

  step(L"Installing the WinUSB driver (this can take a minute)");
  wdi_options_install_driver options{};
  options.pending_install_timeout = 120000;  // wait this long for an installation Windows has under way
  r = wdi_install_driver(device, dir8.c_str(), inf_name, &options);
  logf(L"wdi_install_driver: %d %s", r, widen(wdi_strerror(r)).c_str());
  wdi_destroy_list(list);
  delete_tree(dir);
  if (r != WDI_SUCCESS) return kDriverInstallFailed;

  // Windows may still be starting the adapter on its new driver.
  step(L"Checking the adapter");
  CMP_WaitNoPendingInstallEvents(15000);
  Found after;
  for (int tries = 0; tries < 20; tries++) {
    after = find_device(job);
    if (after.present && is_winusb(after)) break;
    Sleep(500);
  }
  logf(L"after: present %d, service \"%s\", inf %s", after.present, after.service.c_str(), after.inf.c_str());
  return after.present && is_winusb(after) ? kDriverOk : kDriverInstallFailed;
}

// ---- restore ---------------------------------------------------------------------------------------------------

// Runs a program from System32 hidden, its output into the log. Returns its exit code, or -1.
int run_system(const wchar_t *exe, const std::wstring &args) {
  wchar_t system[MAX_PATH];
  if (!GetSystemDirectoryW(system, MAX_PATH)) return -1;
  const std::wstring path = std::wstring(system) + L"\\" + exe;
  std::wstring command = L"\"" + path + L"\" " + args;
  logf(L"run: %s", command.c_str());

  SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
  HANDLE read = nullptr, write = nullptr;
  if (!CreatePipe(&read, &write, &sa, 0)) return -1;
  SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW si{};
  si.cb = sizeof si;
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdOutput = si.hStdError = write;
  PROCESS_INFORMATION pi{};
  const BOOL ok = CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                 system, &si, &pi);
  CloseHandle(write);
  if (!ok) {
    logf(L"could not start it: error %lu", GetLastError());
    CloseHandle(read);
    return -1;
  }
  std::string output;
  char buf[1024];
  DWORD got = 0;
  while (ReadFile(read, buf, sizeof buf, &got, nullptr) && got) output.append(buf, got);
  CloseHandle(read);
  WaitForSingleObject(pi.hProcess, 180000);
  DWORD code = static_cast<DWORD>(-1);
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  // (its text is in the console's code page; good enough for a log)
  std::wstring text(output.size(), L'\0');
  const int n = MultiByteToWideChar(CP_OEMCP, 0, output.data(), static_cast<int>(output.size()), text.data(),
                                    static_cast<int>(text.size()));
  text.resize(static_cast<size_t>(n > 0 ? n : 0));
  logf(L"exit code %lu, output:\n%s", code, text.c_str());
  return static_cast<int>(code);
}

// The certificate libwdi made for this adapter's driver package (its private key was deleted when it was made)
// out of the two stores it was put in.
void remove_certificates(const Job &job) {
  wchar_t subject[80];
  swprintf_s(subject, L"USB\\VID_%04X&PID_%04X (libwdi autogenerated)", job.vid, job.pid);
  for (const wchar_t *name : {L"Root", L"TrustedPublisher"}) {
    const HCERTSTORE store = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_SYSTEM_STORE_LOCAL_MACHINE, name);
    if (!store) continue;
    int removed = 0;
    for (;;) {
      // (deleting frees the context, so the search starts over each time)
      PCCERT_CONTEXT cert = CertFindCertificateInStore(store, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0,
                                                       CERT_FIND_SUBJECT_STR_W, subject, nullptr);
      if (!cert) break;
      if (!CertDeleteCertificateFromStore(cert)) break;
      if (++removed > 50) break;
    }
    logf(L"certificates \"%s\" removed from %s: %d", subject, name, removed);
    CertCloseStore(store, 0);
  }
}

int restore(const Job &job) {
  Found now = find_device(job);
  if (!now.present) return kDriverNoDevice;
  bool reboot = false;
  int removed = 0;
  // More than one WinUSB package can match the adapter (Zadig run twice): Windows falls back from one to the next.
  for (int round = 0; round < 6; round++) {
    logf(L"device %s: service \"%s\", inf %s, provider \"%s\"", now.instance.c_str(), now.service.c_str(),
         now.inf.c_str(), now.provider.c_str());
    if (!is_winusb(now)) break;
    // Only a package that libwdi made (FPVCam's or Zadig's): never one that came with Windows or with a product.
    if (!is_oem_inf(now.inf) || _wcsicmp(now.provider.c_str(), L"libwdi") != 0) {
      logf(L"not a libwdi driver package: left alone");
      return removed ? kDriverRemoveFailed : kDriverNotWinUsb;
    }
    step(L"Removing the WinUSB driver");
    const int code = run_system(L"pnputil.exe", L"/delete-driver " + now.inf + L" /uninstall /force");
    if (code == ERROR_SUCCESS_REBOOT_REQUIRED || code == ERROR_SUCCESS_RESTART_REQUIRED) reboot = true;
    else if (code != 0) return kDriverRemoveFailed;
    removed++;
    step(L"Waiting for Windows to set the adapter up again");
    CMP_WaitNoPendingInstallEvents(20000);
    Sleep(1000);
    now = find_device(job);
    if (!now.present) break;  // (it is being set up again, or was unplugged)
  }
  if (!removed) return kDriverNotWinUsb;
  remove_certificates(job);
  // Have Windows look for the best driver that is left: the Wi-Fi one, if it has it.
  run_system(L"pnputil.exe", L"/scan-devices");
  CMP_WaitNoPendingInstallEvents(20000);
  now = find_device(job);
  logf(L"after: present %d, service \"%s\", inf %s", now.present, now.service.c_str(), now.inf.c_str());
  if (now.present && is_winusb(now)) return kDriverRemoveFailed;
  return reboot ? kDriverRebootNeeded : kDriverOk;
}

// ---- the window ------------------------------------------------------------------------------------------------

DWORD WINAPI worker(void *param) {
  const Job &job = *static_cast<const Job *>(param);
  int code;
  try {
    code = job.install ? install(job) : restore(job);
  } catch (...) {
    code = kDriverInstallFailed;
  }
  logf(L"result: %d %s", code, driver_exit_text(code));
  PostMessageW(g_window, kMsgDone, static_cast<WPARAM>(code), 0);
  return 0;
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
  switch (message) {
    case kMsgStep:
      if (g_text) SetWindowTextW(g_text, reinterpret_cast<const wchar_t *>(lparam));
      return 0;
    case kMsgLog: {
      // one of libwdi's own messages (or its installer's) is waiting: into the log
      char line[1024];
      DWORD size = 0;
      if (wdi_read_logger(line, sizeof line - 1, &size) == WDI_SUCCESS && size) {
        line[std::min<DWORD>(size, sizeof line - 1)] = 0;
        logf(L"  libwdi: %s", widen(line).c_str());
      }
      return 0;
    }
    case kMsgDone:
      PostQuitMessage(static_cast<int>(wparam));
      return 0;
    case WM_CLOSE:
      return 0;  // not while a driver is being installed
    case WM_CTLCOLORSTATIC:
      SetBkMode(reinterpret_cast<HDC>(wparam), TRANSPARENT);
      return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

bool make_window(HINSTANCE instance, bool install) {
  INITCOMMONCONTROLSEX controls{sizeof controls, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
  InitCommonControlsEx(&controls);
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = window_proc;
  wc.hInstance = instance;
  wc.lpszClassName = L"FPVCamDriverWindow";
  wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
  wc.hCursor = LoadCursorW(nullptr, IDC_WAIT);
  wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
  RegisterClassExW(&wc);
  const UINT dpi = GetDpiForSystem();
  const auto px = [dpi](int v) { return MulDiv(v, static_cast<int>(dpi), 96); };
  const int w = px(420), h = px(130);
  g_window = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName,
                             install ? L"FPVCam: installing the WinUSB driver" : L"FPVCam: restoring the Wi-Fi driver",
                             WS_OVERLAPPED | WS_CAPTION, (GetSystemMetrics(SM_CXSCREEN) - w) / 2,
                             (GetSystemMetrics(SM_CYSCREEN) - h) / 2, w, h, nullptr, nullptr, instance, nullptr);
  if (!g_window) return false;
  NONCLIENTMETRICSW metrics{};
  metrics.cbSize = sizeof metrics;
  SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof metrics, &metrics, 0);
  const HFONT font = CreateFontIndirectW(&metrics.lfMessageFont);
  RECT client;
  GetClientRect(g_window, &client);
  g_text = CreateWindowExW(0, L"STATIC", L"Starting", WS_CHILD | WS_VISIBLE | SS_NOPREFIX, px(16), px(16),
                           client.right - px(32), px(20), g_window, nullptr, instance, nullptr);
  SendMessageW(g_text, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
  const HWND bar = CreateWindowExW(0, PROGRESS_CLASSW, nullptr, WS_CHILD | WS_VISIBLE | PBS_MARQUEE, px(16), px(48),
                                   client.right - px(32), px(16), g_window, nullptr, instance, nullptr);
  SendMessageW(bar, PBM_SETMARQUEE, TRUE, 30);
  ShowWindow(g_window, SW_SHOWNORMAL);
  UpdateWindow(g_window);
  return true;
}

bool parse(Job *job) {
  int argc = 0;
  wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (!argv) return false;
  bool ok = argc >= 2, have_vid = false, have_pid = false;
  if (ok) {
    if (!_wcsicmp(argv[1], L"install")) job->install = true;
    else if (!_wcsicmp(argv[1], L"restore")) job->install = false;
    else ok = false;
  }
  for (int i = 2; ok && i < argc; i++) {
    const std::wstring a = argv[i];
    if (i + 1 >= argc) {
      ok = false;
    } else if (a == L"--vid" || a == L"--pid") {
      wchar_t *end = nullptr;
      const unsigned long v = wcstoul(argv[++i], &end, 16);
      if (!end || *end || v == 0 || v > 0xFFFF) ok = false;
      (a == L"--vid" ? job->vid : job->pid) = static_cast<uint16_t>(v);
      (a == L"--vid" ? have_vid : have_pid) = true;
    } else if (a == L"--instance") {
      job->instance = argv[++i];
    } else {
      ok = false;
    }
  }
  LocalFree(argv);
  if (!ok || !have_vid || !have_pid) return false;
  // An instance id, if given, must be this device's own: "USB\VID_xxxx&PID_xxxx\<serial>", nothing else.
  if (!job->instance.empty()) {
    wchar_t prefix[40];
    swprintf_s(prefix, L"USB\\VID_%04X&PID_%04X\\", job->vid, job->pid);
    if (job->instance.size() > 200 || _wcsnicmp(job->instance.c_str(), prefix, wcslen(prefix)) != 0) return false;
    for (const wchar_t c : job->instance.substr(wcslen(prefix)))
      if (c < 0x20 || c > 0x7E || wcschr(L"\\/\"*?<>|", c)) return false;
  }
  return true;
}

}  // namespace

#ifdef FPVCAM_DRIVER_PROBE
// fpvcam_driverprobe: the same code built without the request for administrator rights, to see what the helper
// would act on. It changes nothing: it reads what Windows and libwdi say about the adapter.
//   fpvcam_driverprobe install|restore --vid 0BDA --pid B812 [--instance "..."]
int wmain() {
  InitializeCriticalSection(&g_log_lock);
  Job job;
  if (!parse(&job)) {
    wprintf(L"arguments not accepted (exit code %d)\n", kDriverBadArgs);
    return kDriverBadArgs;
  }
  wprintf(L"%s %04X:%04X instance \"%s\"\n", job.install ? L"install" : L"restore", job.vid, job.pid,
          job.instance.c_str());
  wprintf(L"elevated: %d, supported id: %d\n", elevated(), is_supported_adapter(job.vid, job.pid));
  if (!is_supported_adapter(job.vid, job.pid)) return kDriverNotSupported;
  const Found f = find_device(job);
  wprintf(L"Windows: present %d, instance %s, service \"%s\", inf %s (added package: %d), provider \"%s\"\n",
          f.present, f.instance.c_str(), f.service.c_str(), f.inf.c_str(), is_oem_inf(f.inf), f.provider.c_str());
  if (!f.present) return kDriverNoDevice;
  wdi_options_create_list list_options{};
  list_options.list_all = TRUE;
  list_options.trim_whitespaces = TRUE;
  wdi_device_info *list = nullptr;
  const int r = wdi_create_list(&list, &list_options);
  wprintf(L"wdi_create_list: %d %s\n", r, widen(wdi_strerror(r)).c_str());
  int matches = 0;
  for (wdi_device_info *d = list; r == WDI_SUCCESS && d; d = d->next) {
    if (d->vid != job.vid || d->pid != job.pid) continue;
    const bool same = d->device_id && _wcsicmp(widen(d->device_id).c_str(), f.instance.c_str()) == 0;
    wprintf(L"libwdi: \"%s\" driver \"%s\" composite %d id %s hardware id %s -> %s\n", widen(d->desc).c_str(),
            widen(d->driver).c_str(), d->is_composite, widen(d->device_id).c_str(), widen(d->hardware_id).c_str(),
            same && !d->is_composite ? L"this is the one" : L"not it");
    matches += same && !d->is_composite;
  }
  if (r == WDI_SUCCESS) wdi_destroy_list(list);
  if (job.install)
    wprintf(L"install would: %s\n", is_winusb(f) ? L"do nothing (already on WinUSB)"
                                     : matches ? L"prepare and install the WinUSB driver" : L"fail (not in libwdi's list)");
  else
    wprintf(L"restore would: %s\n",
            !is_winusb(f) ? L"do nothing (not on WinUSB)"
            : is_oem_inf(f.inf) && !_wcsicmp(f.provider.c_str(), L"libwdi") ? (L"remove " + f.inf + L" with pnputil").c_str()
                                                                            : L"refuse (not a libwdi package)");
  return matches == 1 ? 0 : 1;
}
#else
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
  InitializeCriticalSection(&g_log_lock);
  static Job job;
  if (!parse(&job)) {
    MessageBoxW(nullptr,
                L"This program changes the driver of an FPVCam adapter. It is started by FPVCam: use the FPVCam "
                L"icon's menu, Adapter.",
                L"FPVCam driver helper", MB_OK | MB_ICONINFORMATION);
    return kDriverBadArgs;
  }
  if (!elevated()) return kDriverNotElevated;
  if (!is_supported_adapter(job.vid, job.pid)) return kDriverNotSupported;

  // The log of this run, in the elevated user's own temporary folder (not a place the starter chooses).
  _wfopen_s(&g_log, (temp_dir() + L"FPVCamDriver.log").c_str(), L"w, ccs=UTF-8");
  logf(L"FPVCamDriver %s: %s %04X:%04X %s", FPVCAM_VERSION_WTEXT, job.install ? L"install" : L"restore", job.vid,
       job.pid, job.instance.c_str());

  // One at a time.
  const HANDLE once = CreateMutexW(nullptr, FALSE, L"Global\\FPVCamDriver.Running");
  if (once && GetLastError() == ERROR_ALREADY_EXISTS) {
    logf(L"another FPVCamDriver is running");
    return kDriverInstallFailed;
  }
  if (!make_window(instance, job.install)) return kDriverInstallFailed;
  wdi_set_log_level(WDI_LOG_LEVEL_INFO);
  wdi_register_logger(g_window, kMsgLog, 0);

  const HANDLE thread = CreateThread(nullptr, 0, worker, &job, 0, nullptr);
  if (!thread) return kDriverInstallFailed;
  MSG msg;
  int code = kDriverInstallFailed;
  for (;;) {
    const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
    if (got <= 0) {
      if (got == 0) code = static_cast<int>(msg.wParam);
      break;
    }
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  WaitForSingleObject(thread, 5000);
  CloseHandle(thread);
  wdi_unregister_logger(g_window);
  DestroyWindow(g_window);
  if (g_log) fclose(g_log);
  if (once) CloseHandle(once);
  return code;
}
#endif
