/* FPVCam compat: WinUSB raw I/O for the stream's bulk-IN reads, on top of <libusb.h>.
 *
 * wifi-sdr keeps a ring of several hundred bulk-IN transfers posted so the adapter never waits for the host. By
 * default WinUSB queues such reads itself and hands the USB controller one at a time, which leaves a gap after
 * every transfer: at 40 MS/s the chip then runs out of room and skips data (MEASURED on Windows 11: a stream
 * fault every half second). With the pipe's RAW_IO policy on, the reads go straight to the controller, as they do
 * on Linux. The policy is set where the reads are prepared, so wifi-sdr's sources stay as they are.
 * SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include_next <libusb.h>

#ifdef __cplusplus
extern "C" {
#endif
void fpvcam_compat_raw_io(libusb_device_handle *dev_handle, unsigned char endpoint, int length);
#ifdef __cplusplus
}
#endif

static inline void fpvcam_compat_fill_bulk_transfer(struct libusb_transfer *transfer,
                                                    libusb_device_handle *dev_handle, unsigned char endpoint,
                                                    unsigned char *buffer, int length,
                                                    libusb_transfer_cb_fn callback, void *user_data,
                                                    unsigned int timeout) {
  if (endpoint & LIBUSB_ENDPOINT_IN) fpvcam_compat_raw_io(dev_handle, endpoint, length);
  libusb_fill_bulk_transfer(transfer, dev_handle, endpoint, buffer, length, callback, user_data, timeout);
}
#define libusb_fill_bulk_transfer fpvcam_compat_fill_bulk_transfer
