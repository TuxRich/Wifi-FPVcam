// FPVCam: resource and command ids. SPDX-License-Identifier: GPL-2.0-only
#pragma once

#define IDI_APP 1
#define IDD_SETTINGS 10

// the settings window
#define IDC_ADAPTER 1001
#define IDC_DRIVER 1002
#define IDC_SYSTEM 1003
#define IDC_CHANNEL 1004
#define IDC_MHZ 1005
#define IDC_SCAN 1006
#define IDC_ANTENNAS 1007
#define IDC_GAIN_AUTO 1008
#define IDC_GAIN 1009
#define IDC_GAIN_LABEL 1010
#define IDC_GAIN_UNIT 1011
#define IDC_COMB 1012
#define IDC_SCAN_START 1013
#define IDC_SCAN_SYSTEMS 1014
#define IDC_AUTOSTART 1015
#define IDC_STATUS 1016
#define IDC_APPLY 1017
#define IDC_CAMERA 1018

// the tray menu
#define IDM_SCAN 100
#define IDM_STOP 101
#define IDM_SETTINGS 102
#define IDM_AUTOSTART 103
#define IDM_LOG 104
#define IDM_ABOUT 105
#define IDM_EXIT 106
#define IDM_DRIVER_INSTALL 110
#define IDM_DRIVER_RESTORE 111
#define IDM_FOUND_BASE 1000   // + index into the found signals
#define IDM_ANALOG_BASE 2000  // + index into the analog channel table
#define IDM_HDZERO_BASE 3000  // + index into the HDZero channel table
