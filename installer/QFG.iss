[Setup]
AppName=QFG
AppVersion=0.1.0
DefaultDirName={autopf}\QFG
DefaultGroupName=QFG
OutputDir=..\releases
OutputBaseFilename=QFG-Setup
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
[Files]
Source: "..\build\Release\QFG.exe"; DestDir: "{app}"
[Icons]
Name: "{group}\QFG"; Filename: "{app}\QFG.exe"
Name: "{autodesktop}\QFG"; Filename: "{app}\QFG.exe"
