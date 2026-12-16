; FPVCam installer (Inno Setup 6). Built by build.ps1 from dist\FPVCam:
;   ISCC /DAppVersion=0.1.0 installer\fpvcam.iss   ->   dist\FPVCam-Setup-0.1.0.exe
;
; The camera component has to be installed for the whole machine, outside any user's folders: Windows loads it
; into its camera service. So this is an all-users installation that needs administrator rights.
; SPDX-License-Identifier: GPL-2.0-only

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

[Setup]
AppId={{6E0C7B3E-3C1B-4B43-9B66-6B8E1B0B5C11}
AppName=FPVCam
AppVersion={#AppVersion}
AppVerName=FPVCam {#AppVersion}
AppPublisher=FPVCam
DefaultDirName={autopf}\FPVCam
DisableDirPage=yes
DefaultGroupName=FPVCam
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Windows 11 (the virtual camera API came with build 22000)
MinVersion=10.0.22000
LicenseFile=LICENSE
SourceDir=..\dist\FPVCam
OutputDir=..
OutputBaseFilename=FPVCam-Setup-{#AppVersion}
SetupIconFile=..\..\app\res\fpvcam.ico
UninstallDisplayIcon={app}\FPVCam.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
; FPVCam.exe holds this mutex while it runs: Setup asks to close it first
AppMutex=FPVCam.Running
; the one per-user entry below ([Registry]) is the uninstalling user's own "Start with Windows" switch
UsedUserAreasWarning=no
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "FPVCam.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "fpvcam_engine.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "FPVCamDriver.exe"; DestDir: "{app}"; Flags: ignoreversion
; The camera's media source: registered for the machine (regsvr32). Windows' camera service may still have the
; old one loaded during an update: then it is replaced at the next restart.
Source: "FPVCamSource.dll"; DestDir: "{app}"; Flags: ignoreversion regserver 64bit restartreplace uninsrestartdelete
Source: "LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion

[Icons]
Name: "{group}\FPVCam"; Filename: "{app}\FPVCam.exe"
Name: "{group}\Uninstall FPVCam"; Filename: "{uninstallexe}"

[Run]
; started as the user who ran Setup, not as administrator
Filename: "{app}\FPVCam.exe"; Description: "Start FPVCam"; Flags: nowait postinstall skipifsilent runasoriginaluser

[UninstallRun]
; close a running FPVCam (it removes its camera as it exits)
Filename: "{cmd}"; Parameters: "/c taskkill /im FPVCam.exe >nul 2>&1 && ping -n 3 127.0.0.1 >nul"; Flags: runhidden; RunOnceId: "CloseFPVCam"

[UninstallDelete]
Type: dirifempty; Name: "{app}"

[Registry]
; the user's own "Start with Windows" entry (FPVCam writes it; removed here for the uninstalling user)
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueName: "FPVCam"; Flags: dontcreatekey uninsdeletevalue

[Messages]
FinishedLabel=FPVCam is installed. It runs in the notification area: right-click its icon to pick a channel, and choose Adapter > Switch to WinUSB driver the first time you plug in your adapter.

[Code]
function InitializeUninstall(): Boolean;
begin
  Result := True;
  if MsgBox('If your adapter should work as a Wi-Fi adapter again, first choose Adapter > Restore Wi-Fi driver ' +
            'in FPVCam''s menu (it needs FPVCam to do that).' + #13#10#13#10 + 'Uninstall FPVCam now?',
            mbConfirmation, MB_YESNO) <> IDYES then
    Result := False;
end;
