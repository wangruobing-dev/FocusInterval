# FocusInterval

[简体中文](README.zh-CN.md)

FocusInterval is a lightweight focus timer for 64-bit Windows 10 and 11. It is built with C++20 and Win32 and ships as a portable executable.

## What's new in v1.3.0

- Choose random reminders or the new Early Choice mode.
- Use a customizable compact rest window and adjust text size for each rest view.
- Skip eye rests within a per-round limit and track countdowns in a minimal desktop widget.

See the [changelog](CHANGELOG.md#v130) for the full release notes.

## Run the portable app

1. Extract `FocusInterval-win-x64.zip` to a folder you intend to keep.
2. If FocusInterval is already running, choose **退出** (Exit) from its system tray menu.
3. Start `FocusInterval.exe`. The app interface is in Simplified Chinese.

Closing the window keeps the timer and reminders active in the system tray. To stop the app completely, use **退出** in the tray menu.

### Timer and reminders

- Start, pause, resume, or reset a session. Each round counts down from the short-break interval. At zero, the next round begins and total focus time keeps accumulating. Reset returns to round 1.
- The app shows random eye-rest reminders and scheduled short-break reminders. Click the reminder card or **开始休息** to rest immediately. The automatic rest delay defaults to 3 minutes. **未处理提醒后自动开始休息** accepts 0–3600 seconds or 0–60 minutes. Set it to zero to open the rest screen as soon as the reminder is due. Saving the delay preserves focus time and any current reminder’s deadline. The new delay applies to the next reminder. Focus time pauses during rest and resumes if it was running before.
- By default, an eye-rest reminder is skipped when the next short break is five minutes away or closer. Set the threshold to `0` to disable early suppression. If both reminders are due together, the short break takes priority.
- Eye-rest reminders are light blue and short-break reminders are warm apricot.
- Set the interval rest and short break durations independently under **计时与提醒**. Their defaults are 10 and 15 seconds, respectively. Each accepts 1–3600 seconds or 1–60 minutes and remembers its selected unit. Saving these durations preserves focus progress and applies to the next rest. A legacy saved duration carries over to interval rests.
- Adjust the timer panel opacity or choose a solid sage green or image background. **开机自启** (Start at Windows sign-in) is off by default. When enabled, the app opens in the tray and starts timing automatically.

### Reminder placement and main window zoom

- Open **调整提醒弹窗** (Adjust reminder popup) under **外观** (Appearance). Drag the card to move it and drag an edge or corner to resize. Choose **完成调整** (Done), then save the settings. Both reminder types share placement and size. **恢复默认** restores the default bottom-right placement and size.
- Drag a live reminder with the left mouse button to move it. The position is saved on release and the automatic rest deadline stays in effect.
- **主窗口缩放** (Main window zoom) offers six levels from 75% to 200%, with 100% as the default. It combines with Windows display scaling and fits the available space.
- Open **关于** (About) from Settings or the tray menu to view the version and links.

### Eye-reminder modes, rest windows, and desktop widget

Open **休息和悬浮窗** (Rest and widget) in Settings.

- **Early choice** is the default for new users. It shows an optional eye-rest button at the minimum interval. If you leave it alone until the maximum, the standard reminder takes over. **Random reminders** pick a time between the configured minimum and maximum. Upgrades keep your saved mode. Both modes respect the eye-reminder avoidance interval before short breaks.
- The rest window defaults to full screen. Choose **局部** (Compact) to preview, move, and resize the window, or set its message. Choose Done and save to keep the changes. Drag the separate sliders to change full-screen and compact rest text. The samples and compact preview update as you drag. Reminder cards have their own placement and size.
- Each focus round allows one eye-rest skip by default. You can skip from a pending eye reminder or during eye rest. A small label shows your remaining skips for the current round. Set the quota to zero to disable skipping. The quota resets at the next round. Short breaks still run as scheduled.
- The optional main-window eye countdown and desktop widget can be enabled independently. The draggable widget fits a single line of text and can show either countdown or both. It stays visible when the main window is in the tray and hides during rest.

### Upgrade or move FocusInterval

FocusInterval stores settings in `%LOCALAPPDATA%\FocusInterval`, so a new portable build can read your existing settings, including automatic rest delays saved in minutes. If you move the executable to a new folder and use sign-in startup, turn the startup option off and save, then turn it on and save again to register the new path.

### Import settings from Time Management

Exit both apps through their tray menus or quit commands. In the extracted FocusInterval directory, run:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\scripts\Import-TimeManagement.ps1
```

The script uses the installed legacy Electron runtime to read a temporary copy of the old settings. It imports timing values, opacity, and compatible image backgrounds. Legacy gradient and video backgrounds use solid sage green. Existing FocusInterval settings are backed up before replacement. Start FocusInterval again to load the imported settings.

## Build and package

Install Visual Studio 2022 Build Tools with the Desktop development with C++ workload, a Windows SDK, and CMake 3.22 or newer. Run these commands in the repository:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix dist
Compress-Archive -LiteralPath dist/FocusInterval.exe,dist/README.md,dist/README.zh-CN.md,dist/CHANGELOG.md,dist/scripts -DestinationPath dist/FocusInterval-win-x64.zip -Force
```

The ZIP includes both guides and the migration scripts. Release builds link the C++ runtime statically and use Windows image decoders.

## Publish on GitHub

Create an empty repository on GitHub and add its HTTPS or SSH URL as a remote:

```powershell
git remote add origin <repository-url>
git push -u origin main
```

Attach the portable ZIP to a GitHub Release. Build output and local app settings stay out of source control.
