# FocusInterval 中文说明

[English](README.md)

FocusInterval 是一款适用于 Windows 10/11 x64 的轻量专注计时器，使用 C++20 和 Win32 开发，解压即可使用。

## v1.2.0 更新

- 「关于 FocusInterval」提供 GitHub 仓库和灵感来源入口。
- 提醒弹窗支持拖动和自定义大小，主计时窗口可独立缩放。
- 未处理提醒的等待时间支持秒和分钟，设为 0 时立即开始休息。

## 下载和使用

1. 将 `FocusInterval-win-x64.zip` 解压到准备长期存放的目录。
2. 如果旧版 FocusInterval 正在运行，从系统托盘菜单选择「退出」。
3. 双击 `FocusInterval.exe` 启动。

关闭主窗口后，计时和提醒会在托盘继续运行。要完全退出，从托盘菜单选择「退出」。

### 计时与提醒

- 可以开始、暂停、恢复和重置计时。每轮按小休间隔倒计时，到零就进入下一轮，专注时间继续累加。重置后回到第 1 轮。
- 支持随机闭眼提醒和定时小休。单击提醒卡片或「开始休息」可立即休息。「未处理提醒后自动开始休息」默认等待 3 分钟，可设为 0–3600 秒或 0–60 分钟。设为 0 时到点直接进入休息。保存该项会保留专注进度和已弹出提醒的时限，新时长从下一条提醒生效。休息期间暂停计时，结束后恢复休息前的运行状态。
- 「临近小休时跳过闭眼提醒」默认是 **5 分钟**，可在设置里修改。填 `0` 可关闭提前避让。两种提醒同时到期时优先小休。
- 闭眼提醒使用浅蓝色，小休提醒使用暖杏色。
- 在「计时与提醒」中可分别设置「间隔休息时长」和「小休时长」，默认分别为 10 秒和 15 秒。每项可选择 1–3600 秒或 1–60 分钟，保存后会记住单位。只改这两项会保留专注进度，新时长从下次休息开始生效。旧配置中的休息时长会沿用为间隔休息时长。
- 「外观」可以调整计时器面板不透明度，或选择纯色护眼绿、图片背景。「开机自启」默认关闭，开启后会在登录 Windows 时启动到托盘并自动开始计时。

### 弹窗位置、尺寸和主窗口缩放

- 在「设置 → 外观」打开「调整提醒弹窗」。拖动卡片移动位置，拖动边缘或边角调整大小，再点「完成调整」并保存。两类提醒共用这套设置。「恢复默认」可恢复右下角的默认弹窗。
- 实际提醒出现后，按住左键拖动，松开时自动记住位置。拖动期间，等待自动休息的倒计时继续。
- 「主窗口缩放」可选 75%～200% 的六个档位，默认 100%。它和 Windows 显示缩放叠加，空间不足时自动适配。
- 「关于」可从设置页或托盘菜单打开，显示版本并提供链接。

### 升级或移动 FocusInterval

设置保存在 `%LOCALAPPDATA%\FocusInterval`。退出旧版后打开新版即可读取原有设置，原先按分钟设置的自动休息等待时间也会保留。如果更换了 EXE 存放目录，而且已经启用自启，请在新版中先关闭自启并保存，再开启并保存，让 Windows 记录新路径。

### 从 Time Management 导入设置

先退出两款应用。在新版解压目录中运行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\scripts\Import-TimeManagement.ps1
```

脚本使用本机已安装的旧 Electron 运行时读取旧设置的临时副本，导入计时参数、不透明度和兼容的图片背景。旧渐变和视频背景会改用纯色护眼绿。导入前会备份已有的 FocusInterval 设置。导入后重新打开 FocusInterval 即可读取。

## 构建和打包

安装 Visual Studio 2022 Build Tools 的「使用 C++ 的桌面开发」工作负载、Windows SDK 和 CMake 3.22 或更新版本。在项目目录执行：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix dist
Compress-Archive -LiteralPath dist/FocusInterval.exe,dist/README.md,dist/README.zh-CN.md,dist/CHANGELOG.md,dist/scripts -DestinationPath dist/FocusInterval-win-x64.zip -Force
```

ZIP 内含中英文说明和迁移脚本。Release 版静态链接 C++ 运行时，并使用 Windows 自带的图像解码器。

## 上传到 GitHub

在 GitHub 创建空仓库，复制其 HTTPS 或 SSH 地址，然后在项目目录执行：

```powershell
git remote add origin <仓库地址>
git push -u origin main
```

便携 ZIP 可以作为 GitHub Release 的附件上传。源码仓库只提交项目文件，本机设置和构建产物留在本地。
