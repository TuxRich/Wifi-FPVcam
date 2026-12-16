/* FPVCam radio engine: a flat C API over kepyur's radio (kp::Radio).
 *
 * The engine DLL is built with GCC (kepyur's DSP code needs it) and the rest of FPVCam with MSVC, so nothing but
 * plain C types crosses this boundary: no C++ objects, no exceptions. Strings are UTF-8, NUL terminated.
 *
 * Functions that fill a text buffer return the length of the whole text (without the NUL); when that is >= cap the
 * text was cut short. Callbacks run on the engine's threads and must return quickly.
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef FPVCAM_ENGINE_H
#define FPVCAM_ENGINE_H

#include <stdint.h>

#if defined(FPVCAM_ENGINE_BUILD)
#define FPV_API __declspec(dllexport)
#else
#define FPV_API __declspec(dllimport)
#endif
#define FPV_CALL __cdecl

#ifdef __cplusplus
extern "C" {
#endif

#define FPV_API_VERSION 1

enum { FPV_KIND_ANALOG = 0, FPV_KIND_HDZERO = 1 };
enum { FPV_SYSTEMS_ANALOG = 1, FPV_SYSTEMS_HDZERO = 2, FPV_SYSTEMS_BOTH = 3 };
enum { FPV_DIVERSITY_ONE = 0, FPV_DIVERSITY_COMBINE = 1, FPV_DIVERSITY_BEST = 2 };
enum { FPV_STD_NONE = 0, FPV_STD_NTSC = 1, FPV_STD_PAL = 2 };
enum { FPV_LOG_DEBUG = 0, FPV_LOG_INFO = 1, FPV_LOG_WARN = 2, FPV_LOG_ERR = 3 };

/* Results of the calls that return int. */
enum {
  FPV_OK = 0,
  FPV_ERR_NOT_FOUND = 1,  /* no supported adapter with the WinUSB driver on the bus */
  FPV_ERR_ACCESS = 2,     /* found, but it could not be opened (wrong driver?) */
  FPV_ERR_BUSY = 3,       /* another program holds the adapter */
  FPV_ERR_OTHER = 4,      /* see fpv_last_error */
  FPV_ERR_NOT_OPEN = 5,
  FPV_ERR_CPU = 6,        /* this build needs CPU features (AVX2) the machine lacks */
  FPV_ERR_NOT_INIT = 7
};

/* Results of fpv_request_usb3. */
enum {
  FPV_USB3_NOT_NEEDED = 0,   /* already SuperSpeed */
  FPV_USB3_UNSUPPORTED = 1,
  FPV_USB3_ALREADY_TRIED = 2, /* switched since power-up and came back at USB 2: a USB 2 port or cable */
  FPV_USB3_REQUESTED = 3,    /* the adapter is re-enumerating now; it is back in 1 to 3 s */
  FPV_USB3_FAILED = 4,
  FPV_USB3_NOT_FOUND = 5
};

/* Gain value for "each system's own automatic gain" (the default). 0 .. 49: fixed, dB. */
#define FPV_GAIN_AUTO 999.0

/* A picture, or with low latency a strip of one. Valid only during the callback. */
typedef struct fpv_frame {
  const uint8_t *data; /* the whole picture: R, G, B, X bytes, line 0 first, width * 4 bytes a line */
  int32_t width, height;
  int32_t y0, y1;      /* the lines that are new with this call: [y0, y1); y1 == height finishes the picture */
  int32_t kind;        /* FPV_KIND_* */
  int32_t analog_std;  /* FPV_STD_* (FPV_STD_NONE for HDZero) */
  int32_t aspect_num, aspect_den; /* the shape the picture is meant to be shown at: 4:3 or 16:9 */
} fpv_frame;

typedef void(FPV_CALL *fpv_frame_fn)(void *user, const fpv_frame *frame);
typedef void(FPV_CALL *fpv_log_fn)(void *user, int level, const char *line);

/* A supported adapter as libusb sees it (whatever driver it has). */
typedef struct fpv_adapter {
  uint16_t vid, pid;
  int32_t bus;
  char port[32];      /* port path, "1" or "1.2" */
  int32_t superspeed; /* 1: on a USB 3 link */
} fpv_adapter;

FPV_API int FPV_CALL fpv_api_version(void);

/* Once, before anything else. Either callback may be NULL. */
FPV_API int FPV_CALL fpv_init(fpv_frame_fn on_frame, fpv_log_fn on_log, void *user);
FPV_API void FPV_CALL fpv_shutdown(void);
FPV_API void FPV_CALL fpv_set_log_debug(int on);
/* The text of the last failure on any thread. */
FPV_API int FPV_CALL fpv_last_error(char *buf, int cap);

/* Is this USB id an adapter the engine can use? Needs no fpv_init. */
FPV_API int FPV_CALL fpv_is_supported(uint16_t vid, uint16_t pid);
/* The first supported adapter on the bus: 1 found (out filled), 0 none, < 0 libusb failed. */
FPV_API int FPV_CALL fpv_find_adapter(fpv_adapter *out);
/* An adapter enumerates at USB 2 after a plug; HDZero and fast scans need USB 3. Returns FPV_USB3_*, and the
 * result's name with any detail in text. The adapter must not be open. */
FPV_API int FPV_CALL fpv_request_usb3(char *text, int cap);

/* Bring the adapter up. Blocks for about 5 s. FPV_OK or FPV_ERR_*. */
FPV_API int FPV_CALL fpv_open(void);
FPV_API void FPV_CALL fpv_close(void);
FPV_API int FPV_CALL fpv_is_open(void);
FPV_API int FPV_CALL fpv_is_superspeed(void);

/* Scan for FPV_SYSTEMS_*, then watch: the signal at prefer_hz / prefer_kind if the scan saw it (0: what is being
 * watched), else the best one found. With nothing found the radio ends idle ("mode":"idle" in the status). */
FPV_API int FPV_CALL fpv_scan(int systems, double prefer_hz, int prefer_kind);
FPV_API int FPV_CALL fpv_stop_scan(void);
/* Tune to hz and decode it as FPV_KIND_*, whether or not anything is there. */
FPV_API int FPV_CALL fpv_watch(double hz, int kind);
FPV_API int FPV_CALL fpv_idle(void);
/* USB soak: stream at rate_sel (1 = 40 MS/s, 2 = 20 MS/s) for seconds and count; the result is in the status. */
FPV_API int FPV_CALL fpv_stream_test(int rate_sel, double seconds);

/* Settings; each takes effect from the next tune or watch. */
FPV_API void FPV_CALL fpv_set_gain(double db);
FPV_API void FPV_CALL fpv_set_diversity(int diversity);
FPV_API void FPV_CALL fpv_set_comb(int on);
FPV_API void FPV_CALL fpv_set_low_latency(int on);

/* kepyur's status object: {"open":..,"mode":"watch","watch":{"locked":..,"fps":..,"bars":..},...} */
FPV_API int FPV_CALL fpv_status_json(char *buf, int cap);
/* What scans have found, best first:
 * [{"kind":0,"hz":5769000000,"mhz":5769,"name":"R4","std":"NTSC","snr_db":31.2,"evm_db":0,"bars":3}, ...] */
FPV_API int FPV_CALL fpv_pilots_json(char *buf, int cap);
/* The standard channels: {"analog":[{"name":"A1","mhz":5865},...],"hdzero":[{"name":"L1","mhz":5362},...]} */
FPV_API int FPV_CALL fpv_channels_json(char *buf, int cap);

#ifdef __cplusplus
}
#endif

#endif /* FPVCAM_ENGINE_H */
