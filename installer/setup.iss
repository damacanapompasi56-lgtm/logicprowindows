; Windows installer (Inno Setup 6). The workflow passes everything from build/appinfo.txt (written by CMake from
; APP_NAME / APP_VERSION in CMakeLists.txt):
;   ISCC.exe "/DAppName=Maşallah Studio" /DAppVersion=0.4.0 /DAppFile=MasallahStudio /DExeDir=... /DIconFile=...\icon.ico
;            /DImageDir=... /DOutDir=... installer\setup.iss
; AppName is what people see (shortcuts, Programs and Features); AppFile is the exe / folder / Setup file name.

#ifndef AppName
  #define AppName "Maşallah Studio"
#endif
#ifndef AppFile
  #define AppFile "MasallahStudio"
#endif
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef ExeDir
  #error ExeDir (the folder that holds the built exe) must be given with /DExeDir=...
#endif
#ifndef IconFile
  #define IconFile "..\resources\icon.ico"
#endif
#ifndef OutDir
  #define OutDir "..\dist"
#endif

[Setup]
AppId={{6C1F8E2A-3B7D-4E59-A1C4-9D2E7F0B5A13}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppName}
DefaultDirName={autopf}\{#AppFile}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\{#AppFile}.exe
UninstallDisplayName={#AppName} {#AppVersion}
OutputDir={#OutDir}
OutputBaseFilename={#AppFile} {#AppVersion} Setup
SetupIconFile={#IconFile}
#ifdef ImageDir
WizardImageFile={#ImageDir}\big.bmp
WizardSmallImageFile={#ImageDir}\small.bmp
#endif
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequiredOverridesAllowed=dialog
CloseApplications=yes

[Languages]
Name: "turkish"; MessagesFile: "compiler:Languages\Turkish.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "{#ExeDir}\{#AppFile}.exe"; DestDir: "{app}"; Flags: ignoreversion
; debug symbols: crash.log then shows function names and line numbers
Source: "{#ExeDir}\{#AppFile}.pdb"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
; voice commands: libvosk + its runtime DLLs and the small Turkish and English models (downloaded by the build into
; voice\model-tr and voice\model-en). no skipifsourcedoesntexist: the installer build fails when a model is missing
Source: "{#ExeDir}\voice\*"; DestDir: "{app}\voice"; Excludes: "model-tr\*,model-en\*"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#ExeDir}\voice\model-tr\*"; DestDir: "{app}\voice\model-tr"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#ExeDir}\voice\model-en\*"; DestDir: "{app}\voice\model-en"; Flags: ignoreversion recursesubdirs createallsubdirs
; Export: ffmpeg encodes MP3, AAC / M4A and MP4 (downloaded by the build into ffmpeg\)
Source: "{#ExeDir}\ffmpeg\*"; DestDir: "{app}\ffmpeg"; Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist

[Registry]
; Windows Error Reporting writes a dump even for crashes that no handler inside the program can see (fail-fast,
; heap corruption, stack overflow in a plug-in): %APPDATA%\<AppFile>\dumps. only for an all-users (admin) install
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps\{#AppFile}.exe"; ValueType: expandsz; ValueName: "DumpFolder"; ValueData: "%APPDATA%\{#AppFile}\dumps"; Flags: uninsdeletekey; Check: IsAdminInstallMode
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps\{#AppFile}.exe"; ValueType: dword; ValueName: "DumpType"; ValueData: "1"; Check: IsAdminInstallMode
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps\{#AppFile}.exe"; ValueType: dword; ValueName: "DumpCount"; ValueData: "5"; Check: IsAdminInstallMode

[UninstallDelete]
; files the program writes next to itself (none by design) and the folders the installer made
Type: dirifempty; Name: "{app}\voice\model-tr"
Type: dirifempty; Name: "{app}\voice\model-en"
Type: dirifempty; Name: "{app}\voice"
Type: dirifempty; Name: "{app}\ffmpeg"
Type: dirifempty; Name: "{app}"

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppFile}.exe"
Name: "{group}\{cm:UninstallProgram,{#AppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppFile}.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppFile}.exe"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent
