@echo off
chcp 65001 >nul
cd /d "%~dp0"
call "%~dp0build.bat" || exit /b 1
set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" (
  echo 没找到 Inno Setup，请先运行：winget install JRSoftware.InnoSetup
  exit /b 1
)
"%ISCC%" /Qp "%~dp0installer\setup.iss" || exit /b 1
echo 打包成功，安装包在 dist 文件夹里
