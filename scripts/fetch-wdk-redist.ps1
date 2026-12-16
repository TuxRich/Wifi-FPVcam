# Fetches Microsoft's WDK 8.0 redistributable components into tools\wdk8 (not checked in).
#
# libwdi, which FPVCamDriver.exe uses to put the WinUSB driver on an adapter, embeds two Microsoft files from it in
# the driver package it makes: WdfCoInstaller01011.dll and winusbcoinstaller2.dll. This is the download libwdi's
# own build uses. The .msi is only unpacked (msiexec /a), nothing is installed, and the two files' Microsoft
# signatures are checked before the build may use them.
# SPDX-License-Identifier: GPL-2.0-only
param([string]$Dest = (Join-Path $PSScriptRoot '..\tools\wdk8'))
$ErrorActionPreference = 'Stop'

$Dest = [System.IO.Path]::GetFullPath($Dest)
$kit = Join-Path $Dest 'Windows Kits\8.0'
$need = @(
  (Join-Path $kit 'redist\wdf\x64\WdfCoInstaller01011.dll'),
  (Join-Path $kit 'redist\wdf\x64\winusbcoinstaller2.dll'))

function Test-Files {
  foreach ($f in $need) {
    if (-not (Test-Path $f)) { return $false }
    $sig = Get-AuthenticodeSignature -LiteralPath $f
    if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notmatch 'O=Microsoft Corporation') {
      throw "Not signed by Microsoft: $f ($($sig.Status))"
    }
  }
  return $true
}

if (Test-Files) { "WDK 8.0 redistributable: already in $kit"; exit 0 }

# (The .msi must not lie in the folder it is unpacked to: msiexec puts a copy of it there under the same name.)
$msi = Join-Path $Dest 'download\wdfcoinstaller.msi'
New-Item -ItemType Directory -Force (Split-Path $msi) | Out-Null
if (-not (Test-Path $msi)) {
  "downloading the WDK 8.0 redistributable components from Microsoft"
  [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
  $ProgressPreference = 'SilentlyContinue'  # (the progress bar makes Invoke-WebRequest many times slower)
  Invoke-WebRequest -Uri 'https://go.microsoft.com/fwlink/p/?LinkID=253170' -OutFile $msi -UseBasicParsing
}
$sig = Get-AuthenticodeSignature -LiteralPath $msi
if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notmatch 'O=Microsoft Corporation') {
  throw "The download is not signed by Microsoft ($($sig.Status)): $msi"
}
"unpacking ($([Math]::Round((Get-Item $msi).Length / 1MB, 1)) MB)"
$p = Start-Process msiexec.exe -ArgumentList '/a', "`"$msi`"", '/qn', "TARGETDIR=`"$Dest`"" -Wait -PassThru
if ($p.ExitCode -ne 0) { throw "msiexec /a failed: $($p.ExitCode)" }
if (-not (Test-Files)) { throw "The co-installers are not where expected under $kit" }
"WDK 8.0 redistributable: ready in $kit"
