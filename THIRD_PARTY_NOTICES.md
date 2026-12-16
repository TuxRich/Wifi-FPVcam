# Third-party notices

FPVCam is free software under the GNU General Public License, version 2 (see [LICENSE](LICENSE)). It is built
from, and distributed with, the work of other projects, each under its own licence. Their source is in this
repository as git submodules at the exact versions built, or comes from the package named.

## What is in each file of a release

| File | Contains | Licence of the whole |
| --- | --- | --- |
| `fpvcam_engine.dll` | FPVCam's engine wrapper, kepyur, wifi-sdr, devourer, libusb, the GCC and mingw-w64 run-time libraries | GPL-2.0 |
| `FPVCam.exe` | FPVCam's tray program (it loads `fpvcam_engine.dll`) | GPL-2.0 |
| `FPVCamSource.dll` | FPVCam's camera media source, structured after VCamSample | GPL-2.0 |
| `FPVCamDriver.exe` | FPVCam's driver helper, libwdi, and inside libwdi's driver package two Microsoft redistributable files | GPL-3.0 (helper, GPL-2.0-or-later, with libwdi, LGPL-3.0) |

`FPVCamDriver.exe` is a separate program on purpose: libwdi's licence (LGPL-3.0) and wifi-sdr's (GPL-2.0-only)
do not allow the two in one program. FPVCam's own source files for the helper (`driver/`, and the headers in
`common/` it uses) are licensed "GPL-2.0-or-later" so that they can be combined with libwdi; the rest of FPVCam's
own source is GPL-2.0-only, like the radio code it is built around.

## kepyur

The radio front end, the analog (NTSC/PAL) and HDZero decoders and the scan logic.
<https://github.com/gilankpam/kepyur>, version 0.0.3 (commit `9dd999e`), submodule `third_party/kepyur`.
GPL-2.0. FPVCam builds its `native/` tree unmodified; small header shims in `engine/compat/` stand in for the
POSIX calls Windows lacks.

## wifi-sdr

Turns the RTL8812BU into a software radio: the programs that run on the adapter's chip and the USB streaming.
<https://github.com/gilankpam/wifi-sdr> (commit `a79f701`), a submodule of kepyur. GPL-2.0-only.

## devourer

User-space driver for Realtek Wi-Fi chips, which wifi-sdr links; it includes register tables and firmware from
Realtek's GPL-2.0 Linux drivers. <https://github.com/snokvist/devourer> (commit `aa669e8`), a submodule of
wifi-sdr. GPL-2.0.

## libusb

USB access, linked statically into `fpvcam_engine.dll` from the MSYS2 package `mingw-w64-ucrt-x86_64-libusb`
(1.0.30). <https://libusb.info>. LGPL-2.1-or-later (`licenses/LGPL-2.1.txt`). Source: <https://github.com/libusb/libusb>,
tag `v1.0.30`; MSYS2's build recipe: <https://packages.msys2.org/base/mingw-w64-libusb>.

## GCC and mingw-w64 run-time libraries

`fpvcam_engine.dll` is built with GCC from MSYS2 (UCRT64) and links its run-time libraries statically:
libstdc++ and libgcc (GPL-3.0-or-later with the GCC Runtime Library Exception), winpthreads (MIT and BSD) and
the mingw-w64 run time (ZPL-2.1 and public domain). <https://gcc.gnu.org>, <https://www.mingw-w64.org>.

## libwdi

The library inside Zadig; `FPVCamDriver.exe` uses it to make, sign and install the WinUSB driver package for
the adapter. <https://github.com/pbatard/libwdi> (commit `30df0c0`, after v1.5.1), submodule
`third_party/libwdi`. Copyright (c) Pete Batard and contributors. LGPL-3.0-or-later
(`licenses/LGPL-3.0.txt`, with `licenses/GPL-3.0.txt`, which it refers to). It is built unmodified, with the
configuration in `driver/libwdi_config/`: to use a changed libwdi, replace the submodule and run `build.ps1`.

## Microsoft WDK 8.0 redistributable components

`WdfCoInstaller01011.dll` and `winusbcoinstaller2.dll`, unmodified and signed by Microsoft, are embedded by
libwdi in the driver package it installs. They are Microsoft's redistributable files from the Windows Driver Kit
8.0 (<https://go.microsoft.com/fwlink/p/?LinkID=253170>), redistributed under the WDK licence terms for
redistributable code. They are not covered by the GPL or LGPL; `scripts/fetch-wdk-redist.ps1` fetches them at
build time.

## VCamSample

`FPVCamSource.dll` follows the structure of Simon Mourier's VCamSample (the activator, media source and media
stream classes and the attributes they set). <https://github.com/smourier/VCamSample>.

```
MIT License

Copyright (c) 2024-2026 Simon Mourier

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Build-time tools (not distributed)

GNU binutils (assembler and linker for the chip's MIPS programs), CMake, Ninja, Inno Setup.

## Source code

The complete source for a release is this repository at the release's tag with its submodules
(`git clone --recurse-submodules`); each release also has a source archive that includes them.
