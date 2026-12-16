// FPVCam compat: the few POSIX calls kepyur and wifi-sdr make that MinGW lacks, on Win32. See the headers beside
// this file; they are put first on those libraries' include paths so their sources compile unmodified.
// SPDX-License-Identifier: GPL-2.0-only
#include <windows.h>

#include <io.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include <libusb.h>  // the real one: the compat directory is not on this file's include path

extern "C" {

// Where the shims report something worth a log line (the engine points it at its log); stderr until then.
static void (*g_note)(const char *) = nullptr;
void fpvcam_compat_set_note(void (*fn)(const char *)) { g_note = fn; }
static void note(const char *text) {
  if (g_note)
    g_note(text);
  else
    fprintf(stderr, "%s\n", text);
}

// See compat/libusb.h. Called for each bulk-IN transfer as it is prepared: several hundred times in a few
// milliseconds when a stream starts, so calls for the pipe just handled are skipped. (By time, not by remembering
// the handle for good: a handle opened later may have the same address.)
// FPVCAM_RAW_IO=0 in the environment leaves the policy alone, to compare.
void fpvcam_compat_raw_io(libusb_device_handle *h, unsigned char endpoint, int length) {
  static SRWLOCK lock = SRWLOCK_INIT;
  static libusb_device_handle *last_h = nullptr;
  static unsigned char last_ep = 0;
  static ULONGLONG last_ms = 0;
  static int off = -1;
  AcquireSRWLockExclusive(&lock);
  if (off < 0) {
    const char *e = getenv("FPVCAM_RAW_IO");
    off = e && e[0] == '0';
    if (off) note("usb: raw I/O left off (FPVCAM_RAW_IO=0)");
  }
  const ULONGLONG now = GetTickCount64();
  const bool seen = h == last_h && endpoint == last_ep && now - last_ms < 200;
  last_h = h;
  last_ep = endpoint;
  last_ms = now;
  ReleaseSRWLockExclusive(&lock);
  if (off || seen || !h) return;

  char text[200];
  if (libusb_endpoint_supports_raw_io(h, endpoint) != 1) {
    snprintf(text, sizeof text, "usb: endpoint 0x%02x has no raw I/O (not a WinUSB device?): reads stay queued", endpoint);
    note(text);
    return;
  }
  // Raw reads must be whole packets and within the controller's limit, or every one of them would fail.
  const int packet = libusb_get_max_packet_size(libusb_get_device(h), endpoint);
  const int most = libusb_get_max_raw_io_transfer_size(h, endpoint);
  if (packet <= 0 || length <= 0 || length % packet != 0 || (most > 0 && length > most)) {
    snprintf(text, sizeof text, "usb: raw I/O not used on endpoint 0x%02x: read of %d bytes, packets of %d, limit %d",
             endpoint, length, packet, most);
    note(text);
    return;
  }
  const int rc = libusb_endpoint_set_raw_io(h, endpoint, 1);
  snprintf(text, sizeof text, "usb: raw I/O on endpoint 0x%02x: %s (reads of %d bytes, packets of %d, limit %d)", endpoint,
           rc == 0 ? "on" : libusb_error_name(rc), length, packet, most);
  note(text);
}

int fpvcam_compat_gettid(void) { return static_cast<int>(GetCurrentThreadId()); }

// kepyur only ever sets its own thread's priority: nice -19 for its USB stream thread (it must take every bank
// before the chip's deadline and does nothing but copy), -10 for its DSP threads.
//
// On Windows there is a thread between those two: libusb's, which takes each finished transfer from the kernel and
// hands it to the stream thread. It runs at normal priority and libusb gives no way to change that, so the DSP
// threads must sit below it, or a busy decoder holds up the USB reads (MEASURED: a stream fault every two
// seconds during a scan). Hence below-normal for them; the engine puts the whole process in the high priority
// class (fpv_init), where below-normal still outranks every ordinary program.
int fpvcam_compat_setpriority(int /*which*/, int /*who*/, int nice) {
  const int p = nice <= -15  ? THREAD_PRIORITY_TIME_CRITICAL
                : nice < 0   ? THREAD_PRIORITY_BELOW_NORMAL
                : nice == 0  ? THREAD_PRIORITY_NORMAL
                             : THREAD_PRIORITY_LOWEST;
  return SetThreadPriority(GetCurrentThread(), p) ? 0 : -1;
}

struct fpvcam_cpu_set {
  unsigned long long bits;
};

static DWORD_PTR process_mask() {
  DWORD_PTR proc = 0, sys = 0;
  if (!GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys)) return 0;
  return proc;
}

int fpvcam_compat_sched_setaffinity(int /*pid*/, size_t /*size*/, const fpvcam_cpu_set *set) {
  const DWORD_PTR want = static_cast<DWORD_PTR>(set->bits) & process_mask();
  if (!want) return -1;
  return SetThreadAffinityMask(GetCurrentThread(), want) ? 0 : -1;
}

// Windows can only read a thread's affinity by setting it: set it to the process's, which returns what it was,
// and put that back.
int fpvcam_compat_sched_getaffinity(int /*pid*/, size_t /*size*/, fpvcam_cpu_set *set) {
  const DWORD_PTR proc = process_mask();
  if (!proc) return -1;
  const DWORD_PTR was = SetThreadAffinityMask(GetCurrentThread(), proc);
  if (!was) return -1;
  SetThreadAffinityMask(GetCurrentThread(), was);
  set->bits = was;
  return 0;
}

int fpvcam_compat_fsync(int fd) { return _commit(fd); }

// Recording hints only (see compat/fcntl.h): nothing to do, and never an error.
int fpvcam_compat_sync_file_range(int /*fd*/, long long /*offset*/, long long /*nbytes*/, unsigned /*flags*/) { return 0; }
int fpvcam_compat_posix_fadvise(int /*fd*/, long long /*offset*/, long long /*len*/, int /*advice*/) { return 0; }

}  // extern "C"
