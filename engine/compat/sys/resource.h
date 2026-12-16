/* FPVCam compat: <sys/resource.h> for MinGW, which has none.
 * kepyur's radio.cpp raises its threads' priority with setpriority(PRIO_PROCESS, gettid(), nice). On Windows that
 * becomes SetThreadPriority on the calling thread (compat_win.cpp). Windows headers are kept out of here on purpose.
 * SPDX-License-Identifier: GPL-2.0-only */
#pragma once

#define PRIO_PROCESS 0

#ifdef __cplusplus
extern "C" {
#endif
int fpvcam_compat_setpriority(int which, int who, int nice);
int fpvcam_compat_gettid(void);
#ifdef __cplusplus
}
#endif

#define setpriority fpvcam_compat_setpriority
#define gettid fpvcam_compat_gettid
