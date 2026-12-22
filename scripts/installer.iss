#ifndef MyAppVersion
  #define MyAppVersion "1.0.0.0"
#endif

[Setup]
AppId={{8E9A7A4E-6A4B-4C7E-9B1A-2B7F4D8C1E01}
AppName=ShellThumbs
AppVersion={#MyAppVersion}
AppVerName=ShellThumbs {#MyAppVersion}
AppPublisher=MrSco
AppPublisherURL=https://github.com/MrSco/ShellThumbs
AppSupportURL=https://github.com/MrSco/ShellThumbs/issues
AppUpdatesURL=https://github.com/MrSco/ShellThumbs/releases
VersionInfoVersion={#Copy(MyAppVersion, 1, Pos("-", MyAppVersion + "-") - 1)}
VersionInfoProductName=ShellThumbs
VersionInfoDescription=ShellThumbs Setup
DefaultDirName={autopf}\ShellThumbs
DisableDirPage=no
DisableProgramGroupPage=yes
DisableReadyPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
OutputDir=..\release
OutputBaseFilename=ShellThumbsSetup
SetupIconFile=..\src\assets\AppIcon.ico
UninstallDisplayIcon={app}\ShellThumbs.exe
UninstallDisplayName=ShellThumbs
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern dynamic
WizardSizePercent=100
WizardImageFile=installer_assets\wizard-100.bmp,installer_assets\wizard-125.bmp,installer_assets\wizard-150.bmp,installer_assets\wizard-175.bmp,installer_assets\wizard-200.bmp
WizardSmallImageFile=installer_assets\wizard-small-100.bmp,installer_assets\wizard-small-125.bmp,installer_assets\wizard-small-150.bmp,installer_assets\wizard-small-175.bmp,installer_assets\wizard-small-200.bmp
WizardImageFileDynamicDark=installer_assets\wizard-100.bmp,installer_assets\wizard-125.bmp,installer_assets\wizard-150.bmp,installer_assets\wizard-175.bmp,installer_assets\wizard-200.bmp
WizardSmallImageFileDynamicDark=installer_assets\wizard-small-100.bmp,installer_assets\wizard-small-125.bmp,installer_assets\wizard-small-150.bmp,installer_assets\wizard-small-175.bmp,installer_assets\wizard-small-200.bmp
WizardImageAlphaFormat=defined
WizardImageStretch=no
WizardImageBackColor=$fbfbfb
WizardImageBackColorDynamicDark=$272727
CloseApplications=force
CloseApplicationsFilter=ShellThumbs.exe
RestartApplications=no

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"

[Messages]
; Without the Ready page, the Tasks page starts the install directly.
en.SelectTasksLabel2=Select the additional tasks you would like Setup to perform while installing [name], then click Install.

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "..\release\ShellThumbs.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\THIRD_PARTY_LICENSES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\ShellThumbs"; Filename: "{app}\ShellThumbs.exe"
Name: "{autodesktop}\ShellThumbs"; Filename: "{app}\ShellThumbs.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\ShellThumbs.exe"; Parameters: "--updated"; Flags: nowait skipifnotsilent; Check: WizardSilent
Filename: "{app}\ShellThumbs.exe"; Description: "{cm:LaunchProgram,ShellThumbs}"; Flags: nowait postinstall skipifsilent runasoriginaluser; Check: not WizardSilent

[UninstallDelete]
Type: filesandordirs; Name: "{localappdata}\ShellThumbs"

[Registry]
Root: HKCU; Subkey: "Software\ShellThumbs"; Flags: uninsdeletekey

[Code]
procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = wpSelectTasks then
    WizardForm.NextButton.Caption := SetupMessage(msgButtonInstall);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Code, I: Integer;
  DllPath: String;
begin
  if CurUninstallStep = usUninstall then
  begin
    if FileExists(ExpandConstant('{app}\ShellThumbs.exe')) then
    begin
      Exec(ExpandConstant('{app}\ShellThumbs.exe'), '--uninstall-all --quiet', '', SW_HIDE, ewWaitUntilTerminated, Code);
      { Wait briefly in case Windows still holds a file lock on the exiting process. }
      for I := 1 to 20 do
      begin
        if not FileExists(ExpandConstant('{app}\ShellThumbs.exe')) then
          Break;
        if DeleteFile(ExpandConstant('{app}\ShellThumbs.exe')) then
          Break;
        Sleep(250);
      end;
    end;

    { Release any COM surrogate lock on ShellThumbs.dll before [UninstallDelete] runs. }
    DllPath := ExpandConstant('{localappdata}\ShellThumbs\ShellThumbs.dll');
    if FileExists(DllPath) and (not DeleteFile(DllPath)) then
    begin
      Exec('taskkill.exe', '/F /IM prevhost.exe /IM dllhost.exe', '', SW_HIDE, ewWaitUntilTerminated, Code);
      for I := 1 to 10 do
      begin
        if not FileExists(DllPath) then
          Break;
        if DeleteFile(DllPath) then
          Break;
        Sleep(200);
      end;
    end;
  end;
end;
