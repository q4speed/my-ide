[Setup]
AppName=Sample IDE
AppVersion=0.1.0
AppId=org.sampleide.desktop
DefaultDirName={localappdata}\Programs\Sample IDE
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\..\dist
OutputBaseFilename=Sample-IDE-Windows-x64
Compression=lzma2
[Files]
Source: "..\..\stage\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs
[Icons]
Name: "{autoprograms}\Sample IDE"; Filename: "{app}\Sample IDE.exe"
