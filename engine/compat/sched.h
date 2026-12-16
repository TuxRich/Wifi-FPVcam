/* FPVCam compat: the Linux CPU affinity calls on top of MinGW's <sched.h>, for kepyur's cores.cpp.
 * One set of up to 64 processors; "pid 0" is the calling thread (compat_win.cpp).
 * SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include_next <sched.h>

#ifndef CPU_SETSIZE
#include <stddef.h>

#define CPU_SETSIZE 64
typedef struct fpvcam_cpu_set {
  unsigned long long bits;
} cpu_set_t;
#define CPU_ZERO(s) ((s)->bits = 0)
#define CPU_SET(c, s) ((s)->bits |= (1ull << ((c)&63)))
#define CPU_ISSET(c, s) ((int)(((s)->bits >> ((c)&63)) & 1))
#define CPU_COUNT(s) __builtin_popcountll((s)->bits)

#ifdef __cplusplus
extern "C" {
#endif
int fpvcam_compat_sched_getaffinity(int pid, size_t size, cpu_set_t *set);
int fpvcam_compat_sched_setaffinity(int pid, size_t size, const cpu_set_t *set);
#ifdef __cplusplus
}
#endif

#define sched_getaffinity fpvcam_compat_sched_getaffinity
#define sched_setaffinity fpvcam_compat_sched_setaffinity
#endif
