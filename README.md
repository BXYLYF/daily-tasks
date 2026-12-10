# 每日任务

一个很小、很快的 Windows 每日任务软件。安装包约 2 MB，运行时内存约 9 MB。

<img src="docs/screenshot.png" width="360" alt="每日任务的界面：顶部是日期和七天选择条，下面是任务清单">

## 下载

到 [Releases](https://github.com/BXYLYF/daily-tasks/releases/latest) 下载 `DailyTasks-Setup-x.x.x.exe`，双击安装。

- 需要 64 位 Windows 10（1703 或更新）或 Windows 11，不需要管理员权限
- 安装包没有购买数字签名，Windows 可能会弹出"已保护你的电脑"。点 **更多信息 → 仍要运行** 即可

## 功能

| 想做什么 | 怎么做 |
|---|---|
| 添加任务 | 在最下面输入，按回车 |
| 完成 / 取消完成 | 点一下那一行 |
| 删除 | 鼠标移到那一行，点右边的 ×（5 秒内可以撤销） |
| 提前安排 | 点左上角的日期，选择今天起 7 天中的一天 |

每天的任务各自独立。过了零点会自动换到新的一天，过去的任务存进 `history.txt`。

## 数据存在哪

`%APPDATA%\DailyTasks`，普通文本文件，用记事本就能看。把这串字粘贴到资源管理器的地址栏就能打开。

- 升级和卸载都不会删除它
- 软件不联网，不上传任何东西

## 自己编译

用 C++ 和 Windows 自带的 Win32 / GDI+ 写成，全部代码在 [`src/main.cpp`](src/main.cpp)，没有其他依赖。

1. 装 [MSYS2](https://www.msys2.org/)，在里面运行 `pacman -S mingw-w64-ucrt-x86_64-gcc`，并把它的 `ucrt64\bin` 加进 PATH
2. 双击 `build.bat` 生成 `每日任务.exe`
3. 想生成安装包，再装 [Inno Setup 6](https://jrsoftware.org/isinfo.php)，双击 `package.bat`
