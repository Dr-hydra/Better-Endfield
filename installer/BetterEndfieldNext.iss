#ifndef StageDir
  #error StageDir must be supplied by BuildInstaller.ps1
#endif
#ifndef OutputDir
  #error OutputDir must be supplied by BuildInstaller.ps1
#endif
#ifndef AppVersion
  ; Supplied by BuildInstaller.ps1 from Directory.Build.props, so that the
  ; installer and the running application always report the same version.
  #error AppVersion must be supplied by BuildInstaller.ps1
#endif

#define AppName "Better Endfield Next"
#define Publisher "Dr.Hydra"

#ifndef FileVersion
  #define FileVersion AppVersion + ".0"
#endif

[Setup]
AppId={{5E32B9A0-79D7-4870-B1C0-93021A7CA978}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#Publisher}
AppPublisherURL=https://github.com/Dr-hydra/Better-Endfield
AppSupportURL=https://github.com/Dr-hydra/Better-Endfield/issues
AppUpdatesURL=https://github.com/Dr-hydra/Better-Endfield/releases
DefaultDirName={localappdata}\Programs\Better Endfield Next
DefaultGroupName=Better Endfield Next
DisableProgramGroupPage=yes
; An upgrade must land on top of the existing installation. Without this the
; wizard still offers the directory page, and a user who installed to another
; drive can confirm the default location instead, leaving the old copy — and
; the shortcuts pointing at it — untouched while the new files go elsewhere.
UsePreviousAppDir=yes
DisableDirPage=auto
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#OutputDir}
OutputBaseFilename=BetterEndfieldNext-{#AppVersion}-Setup
SetupIconFile=..\ui\BetterEndfieldNext.Wpf\Images\icon.ico
WizardSmallImageFile=..\ui\BetterEndfieldNext.Wpf\Images\gilberta.png
UninstallDisplayIcon={app}\BetterEndfieldNext.exe
InfoBeforeFile=DISCLAIMER.zh-CN.txt
LicenseFile=..\LICENSE
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
; Ask Restart Manager to close applications using installed files gracefully.
; Do not force termination when a process still has unsaved work.
CloseApplications=yes
RestartApplications=no
VersionInfoVersion={#FileVersion}
VersionInfoCompany={#Publisher}
VersionInfoDescription=Better Endfield Next Installer
VersionInfoProductName={#AppName}
VersionInfoProductVersion={#FileVersion}

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"; InfoBeforeFile: "DISCLAIMER.en.txt"
Name: "chinesesimp"; MessagesFile: "Languages\ChineseSimplified.isl"; InfoBeforeFile: "DISCLAIMER.zh-CN.txt"

[CustomMessages]
en.LaunchProgram=Launch Better Endfield Next
chinesesimp.LaunchProgram=启动 Better Endfield Next
en.GetDesktopRuntime=Open Microsoft's download page for .NET 10 Desktop Runtime (Windows x64)
chinesesimp.GetDesktopRuntime=打开微软下载页，获取 .NET 10 桌面运行时（Windows x64）

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
; Publish the new baseline marker last. The client verifies the bundled
; inventory before retiring previous managed versions, including ZIP upgrades.
Source: "{#StageDir}\*"; DestDir: "{app}"; Excludes: "\resources\core\windows\.bundled"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\resources\core\windows\.bundled"; DestDir: "{app}\resources\core\windows"; Flags: ignoreversion

[InstallDelete]
; The WPF preview used a separate executable. The release replaces the original entry point.
Type: files; Name: "{app}\BetterEndfieldNext.Wpf.exe"
Type: files; Name: "{app}\preview-install-root.txt"
; PyInstaller onedir payloads are replaced as a directory. Leaving files from
; an older Python/runtime inside it breaks otherwise valid upgrades.
Type: filesandordirs; Name: "{app}\tools\BemConverter\_internal"

[Icons]
Name: "{autoprograms}\Better Endfield Next"; Filename: "{app}\BetterEndfieldNext.exe"; WorkingDir: "{app}"
Name: "{autodesktop}\Better Endfield Next"; Filename: "{app}\BetterEndfieldNext.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "https://dotnet.microsoft.com/download/dotnet/10.0"; Description: "{cm:GetDesktopRuntime}"; Flags: shellexec nowait postinstall skipifsilent; Check: not HasDesktopRuntime
Filename: "{app}\BetterEndfieldNext.exe"; Description: "{cm:LaunchProgram}"; WorkingDir: "{app}"; Flags: nowait postinstall skipifsilent; Check: HasDesktopRuntime

[UninstallRun]
; 清理写入游戏目录的全部文件：XInput 代理与显示增强组件。旧安装记录的是
; --uninstall-xinput-silent，程序仍接受该参数。
Filename: "{app}\BetterEndfieldNext.exe"; Parameters: "--uninstall-game-files-silent"; WorkingDir: "{app}"; RunOnceId: "RemoveGameDirectoryFiles"; Flags: runhidden waituntilterminated skipifdoesntexist

[Code]
// The x64 runtime installer records its shared frameworks in the 32-bit view.
// This only selects the optional finish-page action. Installation always proceeds.
function HasDesktopRuntime: Boolean;
var
  Versions: TArrayOfString;
  I: Integer;
begin
  Result := False;
  if RegGetValueNames(HKLM32, 'SOFTWARE\dotnet\Setup\InstalledVersions\x64\sharedfx\Microsoft.WindowsDesktop.App', Versions) then
    for I := 0 to GetArrayLength(Versions) - 1 do
      if (Pos('10.0.', Versions[I]) = 1) and (Pos('-', Versions[I]) = 0) then
      begin
        Result := True;
        Exit;
      end;
end;
