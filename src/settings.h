#pragma once

#include "timer.h"

#include <array>
#include <filesystem>
#include <string>

namespace focus {

inline constexpr int secondsInMinute = 60;
inline constexpr int maxRestSeconds = 3600;

inline constexpr std::array mainZoomLevels{75, 100, 125, 150, 175, 200};
inline constexpr int alertPositionScale = 10000;
inline constexpr int minAlertWidth = 300;
inline constexpr int minAlertHeight = 150;
inline constexpr int maxAlertDimension = 16384;

struct AlertPlacement {
    int width = 320;
    int height = 165;
    std::wstring monitor;
    int x = alertPositionScale;
    int y = alertPositionScale;
};

struct Settings {
    Timing timing;
    int opacity = 70;
    std::wstring imagePath;
    bool eyeRestInMinutes = false;
    bool shortRestInMinutes = false;
    bool forceRestInMinutes = true;
    int mainZoom = 100;
    AlertPlacement alert;
};

[[nodiscard]] std::filesystem::path dataDirectory();
[[nodiscard]] bool validSettings(const Settings& settings);
[[nodiscard]] Settings loadSettings();
void saveSettings(const Settings& settings);

}  // namespace focus
