# FPVCam

Receive analog or HDZero FPV video with a cheap RTL8812BU Wi-Fi adapter and use it in Windows as a camera.

FPVCam sits in the notification area. It turns the adapter into a video receiver with the radio and decoders of
[kepyur](https://github.com/gilankpam/kepyur), and shows the picture to Windows as a camera named **FPVCam**
that any program can open: Camera, OBS, FPVTrackside, vMix, a browser.

- finds supported adapters and puts the WinUSB driver on them itself (no Zadig), and takes it off again
- scans for analog (NTSC/PAL) and HDZero signals, or tunes to the channel you pick
- channel choice from the icon's right-click menu or a small settings window
- the camera is there while FPVCam runs and gone when it exits

> **Status: early.** The radio, the scan, the picture path and the camera component have been tested on one PC
> with a generic `0bda:b812` adapter; see [What has been tested](#what-has-been-tested).

## What you need

- **Windows 11** (the virtual camera API does not exist in Windows 10)
- an **RTL8812BU adapter**: TP-Link Archer T3U, T3U Plus or T4U v3, or a generic one with USB id `0bda:b812`
- a **USB 3 port** for it, directly on the PC (no USB 2 hub or extension lead: video needs the speed)
- a processor with AVX2 (about any PC since 2015). HDZero needs a fast one; analog is light.
- an analog or HDZero video transmitter to receive

## Install

Run `FPVCam-Setup-x.y.z.exe` from the [releases](../../releases). It is not signed, so Windows SmartScreen
asks before running it ("More info", then "Run anyway").

## First use

1. Plug in the adapter and start FPVCam. Its icon appears in the notification area (the `^` near the clock).
2. The first time, the adapter still has its Wi-Fi driver. Right-click the icon and choose
   **Adapter > Switch to WinUSB driver...**. Windows asks for administrator rights; the swap takes up to a
   minute. From then on the adapter is a video receiver on this PC and no longer a Wi-Fi adapter, until you
   choose **Adapter > Restore Wi-Fi driver...**.
3. FPVCam scans for signals and shows the strongest. Or pick a channel: **Analog > Raceband > R4**, **HDZero >
   R1**, or one under **Found signals**.
4. In the program where you want the video, choose the camera **FPVCam**.

The dot on the icon says how things stand: green is video, amber is no signal yet (or scanning), red is a problem
(the tooltip and the top line of the menu say which).

While there is no video the camera shows a card that says why: "No signal: R4 5769 MHz analog", "No adapter",
and so on.

## Settings

Right-click the icon, **Settings...** (or double-click the icon):

- **Channel**: system (analog or HDZero), a standard channel or any frequency in MHz
- **Antennas**: one, both combined (rides out fades, costs processor time), or the better of the two
- **Gain**: automatic, or fixed in dB
- **Comb filter** for analog: cleaner fine detail and no rainbow fringes, for more processor use
- **Scan when FPVCam starts**, and what to scan for
- **Start FPVCam when I sign in to Windows**

Settings are kept in `%APPDATA%\FPVCam\config.json`.

## If something does not work

- **"The adapter is on a USB 2 port"**: use a USB 3 port (usually blue) on the PC itself. The adapter is switched
  to USB 3 by FPVCam each time it is plugged in; behind a USB 2 hub or lead that cannot work.
- **Picture breaks up, or HDZero and the scan are unreliable**: both run the adapter at its top rate, which leaves
  little headroom on the USB link. Try another USB 3 port: ports differ a lot, as kepyur's authors found too.
  Analog watching uses half the rate and is far less sensitive to this.
- **No camera named FPVCam**: the top of the icon's menu says why. The camera component is registered by the
  installer; a copy of FPVCam run from a folder without installing has no camera.
- **The adapter is not found after the driver swap**: unplug it and plug it in again.
- **Logs**: `%APPDATA%\FPVCam\FPVCam.log` (menu: **Open log file**), and for the driver swap `FPVCamDriver.log`
  in the temporary folder of the account that gave administrator rights.

To get Wi-Fi back on the adapter choose **Adapter > Restore Wi-Fi driver...** before uninstalling FPVCam.

## What has been tested

On one PC (Windows 11, Intel i9-9880H, generic `0bda:b812` adapter on USB 3):

- the adapter opens, loads its firmware and streams. On that PC's port about one block of samples in 10,000 is
  lost at 20 MS/s (analog watching: a few picture lines every few seconds) and about one in 500 at 40 MS/s
  (scan, HDZero); a better port should lose fewer
- a 49-channel scan for both systems completes in about 10 s
- kepyur's own tests that need no adapter (analog and HDZero decoders, antenna combining: 1,400 checks) pass in
  the Windows build
- the tray program finds the adapter, switches it to USB 3, scans, tunes, and recovers its state on exit
- the camera component delivers NV12 and YUY2 at 1280x720, 60 and 30 pictures a second, when loaded directly by
  a test program; the scaler was checked with test pictures in every size the radio delivers
- the driver helper's device lookup and its matching against libwdi's device list, read-only
- the installer builds

Not tested yet: reception of a real transmitter's picture on Windows, the camera through Windows' camera service
in real programs (it needs the installed, registered component), the driver swap and restore themselves, and
running the installer and uninstaller (all of these need administrator approval or a transmitter).

## Building

You need git, Visual Studio 2022 or later with the C++ workload (or the Build Tools), and
[MSYS2](https://www.msys2.org) in `C:\msys64`. Then:

```powershell
git clone --recurse-submodules <this repository>
cd Wifi-FPVcam
.\build.ps1
```

The script installs the MSYS2 packages it needs, builds GNU binutils for MIPS once (the programs that run on the
Wi-Fi chip are assembled with them; about 10 minutes), fetches Microsoft's WDK 8.0 redistributable (for the
WinUSB driver package), builds everything and stages `dist\FPVCam`. With
[Inno Setup 6](https://jrsoftware.org/isinfo.php) installed it also makes `dist\FPVCam-Setup-x.y.z.exe`.
Without it, `scripts\install-dev.ps1` installs the staged build (it asks for administrator rights).

Two compilers are involved because kepyur's signal processing code needs GCC, while the camera component and
the programs are built with Microsoft's:

```
FPVCam.exe            tray program (MSVC), not elevated
  |- fpvcam_engine.dll    kepyur + wifi-sdr + devourer + libusb behind a C interface (GCC, engine/)
  |- pictures -> shared memory (common/framebus.h) -> FPVCamSource.dll
  |                       the camera's media source, loaded by Windows' camera service (MSVC, vcam/)
  `- FPVCamDriver.exe     elevated helper: WinUSB driver on and off the adapter, with libwdi (MSVC, driver/)
```

Test tools, built alongside: `fpvcam_cli` (the engine from a console: scan, watch, stream test, save a
picture), `fpvcam_vcamtest` (the camera without the radio), `fpvcam_driverprobe` (what the driver helper would
do, without doing it), and `scripts/engine-tests.sh` (kepyur's tests that need no adapter, from an MSYS2 UCRT64
shell).

## Licence and credits

FPVCam is free software under the [GNU General Public License, version 2](LICENSE), without warranty.
All the hard parts are other people's work: [kepyur](https://github.com/gilankpam/kepyur) and
[wifi-sdr](https://github.com/gilankpam/wifi-sdr) (the radio and the decoders),
[devourer](https://github.com/snokvist/devourer), [libusb](https://libusb.info),
[libwdi](https://github.com/pbatard/libwdi) (the driver installation, from Zadig) and
[VCamSample](https://github.com/smourier/VCamSample) (how to write a Windows 11 virtual camera).
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) has the details and licences.

FPVCam only receives. Receive only what you are allowed to where you live.
