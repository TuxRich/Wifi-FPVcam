# Builds FPVCam: the radio engine with MSYS2 GCC, everything else with Visual Studio's compiler, then stages dist\
# and, if Inno Setup is installed, the installer.
#
#   .\build.ps1                 everything
#   .\build.ps1 -Engine         the engine only          .\build.ps1 -Apps     the MSVC programs only
#   .\build.ps1 -Clean          from scratch (keeps tools\)
#
# Needs: git, Visual Studio 2022 or later with "Desktop development with C++" (or its Build Tools), and MSYS2 in
# C:\msys64 (https://www.msys2.org). The script installs the MSYS2 packages it needs, builds GNU binutils for MIPS
# once into tools\mipsel (about 10 minutes) and fetches Microsoft's WDK 8.0 redistributable into tools\wdk8.
# SPDX-License-Identifier: GPL-2.0-only
param(
  [switch]$Engine,
  [switch]$Apps,
  [switch]$Clean,
  [string]$Msys = $(if ($env:MSYS2_ROOT) { $env:MSYS2_ROOT } else { 'C:\msys64' }),
  [string]$March = 'x86-64-v3'  # the engine's CPU baseline (AVX2); '' for any x86-64
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
Set-Location $root
$all = -not ($Engine -or $Apps)

function Step($text) { Write-Host "`n== $text" -ForegroundColor Cyan }
function Fail($text) { Write-Host "error: $text" -ForegroundColor Red; exit 1 }

# A command in the MSYS2 UCRT64 environment, from the repository's root.
function Invoke-Msys([string]$command) {
  $bash = Join-Path $Msys 'usr\bin\bash.exe'
  if (-not (Test-Path $bash)) { Fail "MSYS2 not found in $Msys (install it from https://www.msys2.org, or pass -Msys)" }
  $env:MSYSTEM = 'UCRT64'
  $env:CHERE_INVOKING = '1'  # stay in the current folder
  & $bash -lc $command
  if ($LASTEXITCODE -ne 0) { Fail "failed: $command" }
}

if ($Clean) {
  Step 'clean'
  foreach ($d in 'build', 'dist') { if (Test-Path $d) { Remove-Item -Recurse -Force $d } }
}

Step 'submodules'
if (Test-Path .git) {
  git submodule update --init third_party/kepyur third_party/libwdi
  # kepyur's own submodules, without the libusb copies (MSYS2's libusb is used) and devourer's reference trees
  git -C third_party/kepyur submodule update --init third_party/wifi-sdr
  git -C third_party/kepyur/third_party/wifi-sdr submodule update --init external/devourer
  if ($LASTEXITCODE -ne 0) { Fail 'git submodule update failed' }
}

if ($all -or $Engine) {
  Step 'MSYS2 packages'
  $packages = 'mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja ' +
              'mingw-w64-ucrt-x86_64-pkgconf mingw-w64-ucrt-x86_64-libusb ' +
              'make texinfo bison flex diffutils patch tar xz wget vim'  # (vim: xxd)
  Invoke-Msys "pacman -S --needed --noconfirm $packages"

  Step 'GNU binutils for MIPS (the Wi-Fi chip''s programs are assembled with them)'
  Invoke-Msys './scripts/build-mips-binutils.sh'

  Step 'radio engine (GCC)'
  $marchArg = "-DFPVCAM_MARCH=$March"
  Invoke-Msys "cmake -S engine -B build/engine -G Ninja -DCMAKE_BUILD_TYPE=Release $marchArg && cmake --build build/engine"
}

if ($all -or $Apps) {
  Step 'WDK 8.0 redistributable (for the WinUSB driver package)'
  & (Join-Path $root 'scripts\fetch-wdk-redist.ps1')
  if ($LASTEXITCODE -ne 0) { Fail 'the WDK redistributable could not be fetched' }

  Step 'camera, tray program and driver helper (MSVC)'
  $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
  if (-not (Test-Path $vswhere)) { Fail 'Visual Studio (or its Build Tools) with the C++ workload is not installed' }
  $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
  if (-not $vs) { Fail 'no Visual Studio installation with the C++ tools was found' }
  $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
  # (Visual Studio brings its own cmake and ninja; they are on PATH after vcvars64)
  $cmd = "call `"$vcvars`" >nul && cmake -S . -B build\msvc -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build\msvc"
  cmd /c $cmd
  if ($LASTEXITCODE -ne 0) { Fail 'the MSVC build failed' }
}

Step 'dist'
$dist = Join-Path $root 'dist\FPVCam'
New-Item -ItemType Directory -Force $dist, (Join-Path $dist 'licenses') | Out-Null
$files = @(
  'build\msvc\bin\FPVCam.exe', 'build\msvc\bin\FPVCamSource.dll', 'build\msvc\bin\FPVCamDriver.exe',
  'build\engine\fpvcam_engine.dll', 'LICENSE', 'THIRD_PARTY_NOTICES.md', 'README.md')
foreach ($f in $files) {
  if (-not (Test-Path $f)) { Fail "missing $f (build that part first)" }
  Copy-Item $f $dist -Force
}
Copy-Item 'LICENSE' (Join-Path $dist 'licenses\GPL-2.0.txt') -Force
Copy-Item 'third_party\libwdi\COPYING' (Join-Path $dist 'licenses\GPL-3.0.txt') -Force
Copy-Item 'third_party\libwdi\COPYING-LGPL' (Join-Path $dist 'licenses\LGPL-3.0.txt') -Force
$libusb = Join-Path $Msys 'ucrt64\share\licenses\libusb\COPYING'
if (Test-Path $libusb) { Copy-Item $libusb (Join-Path $dist 'licenses\LGPL-2.1.txt') -Force }
Get-ChildItem $dist -File | ForEach-Object { '{0,10:N0}  {1}' -f $_.Length, $_.Name }

$version = (Select-String -Path CMakeLists.txt -Pattern 'project\(FPVCam VERSION ([0-9.]+)').Matches[0].Groups[1].Value
$iscc = @("${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
          "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if ($iscc) {
  Step "installer (FPVCam $version)"
  & $iscc /Qp "/DAppVersion=$version" installer\fpvcam.iss
  if ($LASTEXITCODE -ne 0) { Fail 'Inno Setup failed' }
  Get-ChildItem dist -Filter 'FPVCam-Setup-*.exe' | ForEach-Object { '{0,10:N0}  {1}' -f $_.Length, $_.Name }
} else {
  Write-Host "`nInno Setup 6 is not installed, so no installer was made (winget install JRSoftware.InnoSetup)."
  Write-Host 'To try this build without one: scripts\install-dev.ps1 (asks for administrator rights).'
}
Write-Host "`ndone: $dist" -ForegroundColor Green
