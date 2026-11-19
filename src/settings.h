#pragma once

#include "timer.h"

#include <filesystem>
#include <string>

namespace focus {

struct Settings {
    Timing timing;
    int opacity = 70;
    std::wstring imagePath;
};

[[nodiscard]] std::filesystem::path dataDirectory();
[[nodiscard]] bool validSettings(const Settings& settings);
[[nodiscard]] Settings loadSettings();
void saveSettings(const Settings& settings);

}  // namespace focus
