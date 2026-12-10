@echo off
chcp 65001 >nul
cd /d "%~dp0src"
windres -c 65001 app.rc -O coff -o app.res.o || goto fail
g++ -std=c++20 -Os -s -static -municode -mwindows -Wall -Wextra -fno-exceptions -fno-rtti -ffunction-sections -Wl,--gc-sections main.cpp app.res.o -o app.exe -lgdiplus -lcomctl32 -ldwmapi -lgdi32 || goto fail
del app.res.o
move /y app.exe "..\每日任务.exe" >nul || goto busy
echo 编译成功：每日任务.exe
exit /b 0

:busy
echo 请先关掉正在运行的"每日任务"，再重新编译。
exit /b 1

:fail
echo 编译失败，请看上面的报错。
exit /b 1
