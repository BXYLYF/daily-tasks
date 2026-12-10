; 安装包脚本。用 Inno Setup 编译（双击 package.bat 会自动调用）
#define AppVer "1.0.0"
#define Url "https://github.com/BXYLYF/daily-tasks"

[Setup]
; AppId 是软件的"身份证号"，以后升级靠它认出旧版，不要改
AppId={{5E0F6C1B-7A43-4D52-9E8B-2C61D8F3A790}
AppName=每日任务
AppVersion={#AppVer}
AppPublisher=BXYLYF
AppPublisherURL={#Url}
AppSupportURL={#Url}/issues
VersionInfoVersion={#AppVer}
; 只装给当前用户，不需要管理员权限
PrivilegesRequired=lowest
DefaultDirName={autopf}\DailyTasks
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.15063
; 软件正在运行时，提示先关掉（名字和 main.cpp 里的一致）
AppMutex=DailyTasksSingleInstance
OutputDir=..\dist
OutputBaseFilename=DailyTasks-Setup-{#AppVer}
SetupIconFile=..\src\app.ico
UninstallDisplayIcon={app}\DailyTasks.exe
UninstallDisplayName=每日任务
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes

[Languages]
Name: "zh"; MessagesFile: "ChineseSimplified.isl"

[Tasks]
Name: "desktop"; Description: "在桌面放一个图标"
Name: "startup"; Description: "开机自动打开"; Flags: unchecked

[Files]
Source: "..\每日任务.exe"; DestDir: "{app}"; DestName: "DailyTasks.exe"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\每日任务"; Filename: "{app}\DailyTasks.exe"
Name: "{autodesktop}\每日任务"; Filename: "{app}\DailyTasks.exe"; Tasks: desktop
Name: "{userstartup}\每日任务"; Filename: "{app}\DailyTasks.exe"; Tasks: startup

[Run]
Filename: "{app}\DailyTasks.exe"; Description: "现在打开每日任务"; Flags: nowait postinstall skipifsilent
