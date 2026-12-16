/* FPVCam compat: fsync on top of MinGW's <unistd.h> (wifi-sdr's recording.cpp).
 * SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include_next <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif
int fpvcam_compat_fsync(int fd);
#ifdef __cplusplus
}
#endif

#ifndef fsync
#define fsync fpvcam_compat_fsync
#endif
