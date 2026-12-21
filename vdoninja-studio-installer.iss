; Inno Setup script for vdo.ninja Director plugin
; Generates installer that copies vdoninja-studio.dll to OBS plugins directory

[Setup]
AppName=vdo.ninja Director
AppVersion=1.0.32
AppId={{B3A7D1E4-5C9F-4E6B-A8C1-D0F2E3A4B5C6}}
AppPublisher=Freebuff
DefaultDirName={commonpf64}\obs-studio\obs-plugins\64bit
PrivilegesRequired=admin
ArchitecturesInstallIn64BitMode=x64
Uninstallable=yes
Compression=lzma
OutputBaseFilename=vdoninja-studio-setup

[Files]
Source: "build\RelWithDebInfo\vdoninja-studio.dll"; DestDir:{commonpf64}\obs-studio\obs-plugins\64bit
Source: "build\rundir\RelWithDebInfo\vdoninja-studio\vdoninja-studio.json"; DestDir:{commonpf64}\obs-studio\obs-plugins\64bit\vdoninja-studio
Source: "build\rundir\RelWithDebInfo\vdoninja-studio\locale\*"; DestDir:{commonpf64}\obs-studio\data\obs-plugins\vdoninja-studio\locale; Flags: recursesubdirs

[InstallDelete]
; Remove old copies left by earlier installs or CMake installs
Type: filesandordirs; Name: "{commonappdata}\obs-studio\plugins\vdoninja-studio"
Type: files; Name: "{commonpf64}\obs-studio\obs-plugins\64bit\vdoninja-studio.pdb"
Type: filesandordirs; Name: "{commonpf64}\obs-studio\obs-plugins\64bit\vdoninja-studio\locale"
Type: filesandordirs; Name: "{commonpf64}\obs-studio\data\obs-plugins\vdoninja-studio"

[Icons]

[Run]
Filename: "{cmd}"; Parameters: "/c echo vdo.ninja Director plugin installed to {commonpf64}\obs-studio\obs-plugins\64bit"

[UninstallDelete]
Type: filesandordirs; Name: "{commonpf64}\obs-studio\obs-plugins\64bit\vdoninja-studio.dll"
Type: filesandordirs; Name: "{commonpf64}\obs-studio\obs-plugins\64bit\vdoninja-studio.pdb"
Type: filesandordirs; Name: "{commonpf64}\obs-studio\obs-plugins\64bit\vdoninja-studio"
Type: filesandordirs; Name: "{commonpf64}\obs-studio\data\obs-plugins\vdoninja-studio"
; Legacy location used by older CMake installs
Type: filesandordirs; Name: "{commonappdata}\obs-studio\plugins\vdoninja-studio"
Type: dirifempty; Name: "{commonappdata}\obs-studio\plugins"