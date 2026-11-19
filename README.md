# FocusInterval

FocusInterval 是一个轻量 Windows 专注计时器。它使用 C++20 和 Win32，应用包无需附带浏览器或 .NET 运行时。

## 使用

- 解压便携包，双击 `FocusInterval.exe`。关闭主窗口会缩到托盘，计时和提醒继续运行。要结束应用，使用托盘菜单的「退出」。
- 开始计时后可以暂停、恢复或重置。首个小休点之后，主倒计时继续显示负数，并继续按小休周期提醒。
- 随机闭眼提醒与周期小休均可在弹窗中开始休息。三分钟未处理会自动进入休息。休息期间暂停专注计时，结束后恢复休息前的运行状态。
- 设置中的「距下次小休不超过多少分钟时，跳过闭眼提醒」默认为 5 分钟。输入 0 可关闭提前避让。两种提醒同时到期时优先显示小休。
- 「登录 Windows 时启动」默认关闭。开启后，应用在当前用户登录后启动到托盘。移动 EXE 后，可在新位置打开应用并重新开启自启。删除便携版之前可先关闭这个开关。
- 背景支持渐变和图片，计时器透明度可调。设置保存在 `%LOCALAPPDATA%\FocusInterval`。

## 本地构建

适用于 Windows 10/11 x64。安装 Visual Studio 2022 Build Tools 的「使用 C++ 的桌面开发」工作负载和 Windows SDK，以及 CMake 3.22 或更新版本。在项目目录执行：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix dist
Compress-Archive -LiteralPath dist/FocusInterval.exe,dist/README.md,dist/scripts -DestinationPath dist/FocusInterval-win-x64.zip -Force
```

构建产物位于 `dist`。应用使用 Windows 自带的图像解码器，Release 版静态链接 C++ 运行时。

## 从 Time Management 迁移设置

先退出 FocusInterval 和旧版，确保旧版已把设置写盘。在仓库目录或便携包解压目录运行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\scripts\Import-TimeManagement.ps1
```

脚本读取旧版 Electron 配置的临时副本，导入计时参数、透明度和背景。视频背景会转为默认渐变。已有 FocusInterval 设置将先备份。迁移使用旧版 Electron，正常运行新版只需要 FocusInterval.exe。

## 上传到 GitHub

在 GitHub 创建同名空仓库，复制其 HTTPS 或 SSH 地址后执行：

```powershell
git remote add origin <仓库地址>
git push -u origin main
```

便携 ZIP 可以单独上传到 GitHub Releases。不要把本机配置或构建目录提交到仓库。
