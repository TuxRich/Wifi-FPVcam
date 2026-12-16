# Installs a build of FPVCam on this PC without the installer: copies dist\FPVCam to C:\Program Files\FPVCam and
# registers the camera component there. Asks for administrator rights (Windows loads a camera component only from
# a place every account can read, registered for the whole machine).
#
#   scripts\install-dev.ps1              install or update, then start FPVCam
#   scripts\install-dev.ps1 -Uninstall   unregister and remove
#
# Run build.ps1 first. A running FPVCam is closed.
# SPDX-License-Identifier: GPL-2.0-only
param([switch]$Uninstall, [switch]$NoStart, [string]$Source = (Join-Path $PSScriptRoot '..\dist\FPVCam'))
$ErrorActionPreference = 'Stop'
$target = Join-Path $env:ProgramFiles 'FPVCam'

$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
  [Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) {
  $Source = [System.IO.Path]::GetFullPath($Source)
  if (-not $Uninstall -and -not (Test-Path (Join-Path $Source 'FPVCam.exe'))) {
    Write-Host "no build in $Source (run build.ps1 first)" -ForegroundColor Red; exit 1
  }
  # Ask a running FPVCam to close, the way its Exit command does (it lets go of the adapter and the camera).
  foreach ($p in Get-Process FPVCam -ErrorAction SilentlyContinue) {
    & taskkill /pid $p.Id 2>&1 | Out-Null
    if (-not $p.WaitForExit(10000)) { Stop-Process -Id $p.Id -Force }
  }
  # The rest again, elevated; then (not elevated) start the program.
  $list = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"", '-Source', "`"$Source`"", '-NoStart')
  if ($Uninstall) { $list += '-Uninstall' }
  try { $p = Start-Process powershell.exe -ArgumentList $list -Verb RunAs -Wait -PassThru }
  catch { Write-Host 'Not done: administrator rights were not given.' -ForegroundColor Yellow; exit 1 }
  if ($p.ExitCode -ne 0) { Write-Host "failed (exit code $($p.ExitCode))" -ForegroundColor Red; exit $p.ExitCode }
  if ($Uninstall) { 'FPVCam removed.'; exit 0 }
  "FPVCam installed in $target"
  if (-not $NoStart) { Start-Process (Join-Path $target 'FPVCam.exe') }
  exit 0
}

try {
  $dll = Join-Path $target 'FPVCamSource.dll'
  if ($Uninstall) {
    if (Test-Path $dll) {
      $p = Start-Process regsvr32.exe -ArgumentList '/s', '/u', "`"$dll`"" -Wait -PassThru
      if ($p.ExitCode -ne 0) { throw "regsvr32 /u failed: $($p.ExitCode)" }
    }
    if (Test-Path $target) { Remove-Item -Recurse -Force $target }
    exit 0
  }
  if (-not (Test-Path (Join-Path $Source 'FPVCam.exe'))) { throw "no build in $Source (run build.ps1)" }
  New-Item -ItemType Directory -Force $target | Out-Null
  # Windows' camera service may still have the camera component loaded from a moment ago: try for a while.
  for ($try = 1; ; $try++) {
    try { Copy-Item (Join-Path $Source '*') $target -Recurse -Force; break }
    catch {
      if ($try -ge 10) { throw "could not copy to $target (is a program still showing the FPVCam camera?): $_" }
      Start-Sleep -Seconds 2
    }
  }
  $p = Start-Process regsvr32.exe -ArgumentList '/s', "`"$dll`"" -Wait -PassThru
  if ($p.ExitCode -ne 0) { throw "regsvr32 failed: $($p.ExitCode)" }
  exit 0
} catch {
  Write-Host $_ -ForegroundColor Red
  Start-Sleep -Seconds 8
  exit 1
}
