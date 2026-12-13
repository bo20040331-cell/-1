; AURORA AI DAW - Windows installer (Inno Setup 6)
; SPDX-License-Identifier: AGPL-3.0-only
;
; Built by the CMake target `aurora_installer` (packaging/CMakeLists.txt), which
; passes the defines below. Building by hand:
;   ISCC /DAppVersion=0.0.1 /DAppExe=<path>\AURORA.exe /DRepoRoot=<repo>
;        /DSourceInfo=<path>\SOURCE.txt /DOutputDir=<dir> [/DMcpExe=<path>\aurora-mcp.exe]
;        packaging\windows\AURORA.iss

#ifndef AppVersion
  #error AppVersion is not defined (pass /DAppVersion=x.y.z)
#endif
#ifndef AppExe
  #error AppExe is not defined (pass /DAppExe=<path to AURORA.exe>)
#endif
#ifndef RepoRoot
  #error RepoRoot is not defined (pass /DRepoRoot=<repository root>)
#endif
#ifndef SourceInfo
  #error SourceInfo is not defined (pass /DSourceInfo=<path to SOURCE.txt>)
#endif
#ifndef OutputDir
  #define OutputDir "."
#endif

[Setup]
; AppId identifies AURORA to Windows across versions (upgrades replace the old
; install). Never change it.
AppId={{625A9BAA-5C83-4386-9FBF-F899F2275999}
AppName=AURORA
AppVersion={#AppVersion}
AppVerName=AURORA {#AppVersion}
AppPublisher=AURORA Project
AppPublisherURL=https://github.com/bo20040331-cell/-1
AppSupportURL=https://github.com/bo20040331-cell/-1/issues
AppUpdatesURL=https://github.com/bo20040331-cell/-1/releases
VersionInfoVersion={#AppVersion}
VersionInfoProductName=AURORA
VersionInfoDescription=AURORA AI DAW Setup
DefaultDirName={autopf}\AURORA
DefaultGroupName=AURORA
DisableProgramGroupPage=yes
; Installs for the current user without admin rights by default; the first
; page lets the user choose "all users" instead (asks for admin then).
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=commandline dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
LicenseFile={#RepoRoot}\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename=AURORA-Setup-{#AppVersion}-x64
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\AURORA.exe
UninstallDisplayName=AURORA {#AppVersion}
; A running AURORA is asked to close before files are replaced or removed.
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#AppExe}"; DestDir: "{app}"; Flags: ignoreversion
#ifdef McpExe
; M6c: the small program AI apps (Claude Desktop, OpenCode...) start to talk
; to AURORA over MCP. Lives next to AURORA.exe (docs/AI_AGENT.md).
Source: "{#McpExe}"; DestDir: "{app}"; Flags: ignoreversion
#endif
Source: "{#RepoRoot}\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "{#RepoRoot}\docs\THIRD_PARTY_LICENSES.md"; DestDir: "{app}"; Flags: ignoreversion
; Where to get the exact source code of this build (AGPL-3.0 section 6).
Source: "{#SourceInfo}"; DestDir: "{app}"; DestName: "SOURCE.txt"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\AURORA"; Filename: "{app}\AURORA.exe"
Name: "{autodesktop}\AURORA"; Filename: "{app}\AURORA.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\AURORA.exe"; Description: "{cm:LaunchProgram,AURORA}"; Flags: nowait postinstall skipifsilent

; User data (settings, plugin list, autosave in %APPDATA%\AURORA, projects,
; recordings in Documents\AURORA) is never touched by the uninstaller.
