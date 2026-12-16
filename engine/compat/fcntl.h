/* FPVCam compat: the Linux file flags and calls wifi-sdr's recording.cpp uses, on top of MinGW's <fcntl.h>.
 * - O_CLOEXEC: handles opened by the C runtime are not inherited unless asked for, so there is nothing to do.
 * - O_DIRECTORY: opening a directory with open() fails on Windows; the caller skips its directory fsync then.
 * - sync_file_range / posix_fadvise: page-cache hints for long recordings. Writeback is left to Windows.
 * SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include_next <fcntl.h>

#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif
#ifndef O_DIRECTORY
#define O_DIRECTORY 0
#endif

#ifndef SYNC_FILE_RANGE_WRITE
#define SYNC_FILE_RANGE_WAIT_BEFORE 1
#define SYNC_FILE_RANGE_WRITE 2
#define SYNC_FILE_RANGE_WAIT_AFTER 4
#endif
#ifndef POSIX_FADV_DONTNEED
#define POSIX_FADV_DONTNEED 4
#endif

#ifdef __cplusplus
extern "C" {
#endif
int fpvcam_compat_sync_file_range(int fd, long long offset, long long nbytes, unsigned flags);
int fpvcam_compat_posix_fadvise(int fd, long long offset, long long len, int advice);
#ifdef __cplusplus
}
#endif

#define sync_file_range fpvcam_compat_sync_file_range
#define posix_fadvise fpvcam_compat_posix_fadvise
