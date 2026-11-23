#pragma once

#include "timer.h"

#include <filesystem>
#include <string>

namespace focus {

inline constexpr int minForceRestMinutes = 1;
inline constexpr int maxForceRestMinutes = 60;
inline constexpr int secondsInMinute = 60;
inline constexpr int maxRestSeconds = 3600;

struct Settings {
    Timing timing;
    int opacity = 70;
    std::wstring imagePath;
    bool eyeRestInMinutes = false;
    bool shortRestInMinutes = false;
};

[[nodiscard]] std::filesystem::path dataDirectory();
[[nodiscard]] bool validSettings(const Settings& settings);
[[nodiscard]] Settings loadSettings();
void saveSettings(const Settings& settings);

}  // namespace focus
