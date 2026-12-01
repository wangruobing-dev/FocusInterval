#include "settings.h"

#include <windows.h>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>

namespace focus {
namespace {

constexpr const wchar_t* settingsFile = L"settings.ini";
constexpr auto monitorIdLimit = std::extent_v<decltype(DISPLAY_DEVICEW::DeviceID)>;

bool inRange(int value, int minimum, int maximum) {
    return value >= minimum && value <= maximum;
}

void readNumber(std::string_view text, int& field, int minimum, int maximum) {
    int value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec == std::errc{} && result.ptr == text.data() + text.size() &&
        inRange(value, minimum, maximum)) {
        field = value;
    }
}

std::wstring fromUtf8(const std::string& value) {
    if (value.empty()) {
        return {};
    }
    const auto length = static_cast<int>(value.size());
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                          length, nullptr, 0);
    if (count == 0) {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), length,
                        result.data(), count);
    return result;
}

std::string toUtf8(const std::wstring& value) {
    if (value.empty()) {
        return {};
    }
    const auto length = static_cast<int>(value.size());
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
                                          length, nullptr, 0, nullptr, nullptr);
    if (count == 0) {
        throw std::runtime_error("Invalid Unicode in settings.");
    }
    std::string result(static_cast<std::size_t>(count), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), length,
                        result.data(), count, nullptr, nullptr);
    return result;
}

bool safeText(std::wstring_view value, std::size_t limit) {
    return value.size() <= limit && value.find_first_of(L"\r\n") == std::wstring::npos &&
           value.find(L'\0') == std::wstring::npos;
}

bool validPlacement(const AlertPlacement& placement) {
    return inRange(placement.width, minAlertWidth, maxAlertDimension) &&
           inRange(placement.height, minAlertHeight, maxAlertDimension) &&
           inRange(placement.x, 0, alertPositionScale) &&
           inRange(placement.y, 0, alertPositionScale) &&
           safeText(placement.monitor, monitorIdLimit - 1);
}

void readPlacement(std::string_view key, std::string_view value, AlertPlacement& placement) {
    if (key == "Width") {
        readNumber(value, placement.width, minAlertWidth, maxAlertDimension);
    } else if (key == "Height") {
        readNumber(value, placement.height, minAlertHeight, maxAlertDimension);
    } else if (key == "X") {
        readNumber(value, placement.x, 0, alertPositionScale);
    } else if (key == "Y") {
        readNumber(value, placement.y, 0, alertPositionScale);
    } else if (key == "Monitor" && value.size() < 4 * monitorIdLimit) {
        auto monitor = fromUtf8(std::string(value));
        if (safeText(monitor, monitorIdLimit - 1)) placement.monitor = std::move(monitor);
    }
}

void writePlacement(std::ostream& stream, std::string_view prefix, const AlertPlacement& placement) {
    stream << prefix << "Width=" << placement.width << '\n'
           << prefix << "Height=" << placement.height << '\n'
           << prefix << "Monitor=" << toUtf8(placement.monitor) << '\n'
           << prefix << "X=" << placement.x << '\n'
           << prefix << "Y=" << placement.y << '\n';
}

void readFlag(std::string_view value, bool& field) {
    int number = field ? 1 : 0;
    readNumber(value, number, 0, 1);
    field = number == 1;
}

}  // namespace

std::filesystem::path dataDirectory() {
    const DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (count == 0) {
        throw std::runtime_error("LOCALAPPDATA is unavailable.");
    }
    std::wstring base(count, L'\0');
    const DWORD copied = GetEnvironmentVariableW(L"LOCALAPPDATA", base.data(), count);
    if (copied == 0 || copied >= count) {
        throw std::runtime_error("Cannot read LOCALAPPDATA.");
    }
    base.resize(copied);
    return std::filesystem::path(base) / L"FocusInterval";
}

bool validSettings(const Settings& settings) {
    const auto& t = settings.timing;
    return inRange(t.eyeMin, 1, 60) && inRange(t.eyeMax, 1, 60) &&
           t.eyeMin < t.eyeMax && inRange(t.breakMinutes, 1, 600) &&
           inRange(t.eyeRestSeconds, 1, maxRestSeconds) && inRange(t.shortRestSeconds, 1, maxRestSeconds) &&
           (!settings.eyeRestInMinutes || t.eyeRestSeconds % secondsInMinute == 0) &&
           (!settings.shortRestInMinutes || t.shortRestSeconds % secondsInMinute == 0) &&
           inRange(t.idleMinutes, 30, 1440) &&
           inRange(t.skipEyeMinutes, 0, 600) &&
           inRange(t.forceRestSeconds, 0, maxRestSeconds) &&
           (!settings.forceRestInMinutes || t.forceRestSeconds % secondsInMinute == 0) &&
           std::ranges::find(mainZoomLevels, settings.mainZoom) != mainZoomLevels.end() &&
           (t.eyeMode == EyeMode::random || t.eyeMode == EyeMode::earlyChoice) &&
           inRange(t.eyeSkipLimit, 0, maxEyeSkips) &&
           validPlacement(settings.alert) && validPlacement(settings.rest) && validPlacement(settings.widget) &&
           safeText(settings.restText, maxRestText) &&
           inRange(settings.fullRestTextPercent, minRestTextPercent, maxRestTextPercent) &&
           inRange(settings.partialRestTextPercent, minRestTextPercent, maxRestTextPercent) &&
           (settings.widgetRound || settings.widgetEye) &&
           inRange(settings.opacity, 10, 95) &&
           safeText(settings.imagePath, 32766);
}

Settings loadSettings() {
    Settings settings;
    int eyeRestInMinutes = 0;
    int shortRestInMinutes = 0;
    int legacyGrace = -1;
    int graceSeconds = -1;
    int graceInMinutes = 1;
    std::ifstream stream(dataDirectory() / settingsFile, std::ios::binary);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        const auto key = std::string_view(line).substr(0, separator);
        const auto value = std::string_view(line).substr(separator + 1);
        auto& t = settings.timing;
        if (key == "eyeMin") {
            readNumber(value, t.eyeMin, 1, 60);
        } else if (key == "eyeMax") {
            readNumber(value, t.eyeMax, 1, 60);
        } else if (key == "breakMinutes") {
            readNumber(value, t.breakMinutes, 1, 600);
        } else if (key == "restSeconds") {
            // Keep the legacy key for the interval rest.
            readNumber(value, t.eyeRestSeconds, 1, maxRestSeconds);
        } else if (key == "shortRestSeconds") {
            readNumber(value, t.shortRestSeconds, 1, maxRestSeconds);
        } else if (key == "eyeRestInMinutes") {
            readNumber(value, eyeRestInMinutes, 0, 1);
        } else if (key == "shortRestInMinutes") {
            readNumber(value, shortRestInMinutes, 0, 1);
        } else if (key == "idleMinutes") {
            readNumber(value, t.idleMinutes, 30, 1440);
        } else if (key == "skipEyeMinutes") {
            readNumber(value, t.skipEyeMinutes, 0, 600);
        } else if (key == "forceRestMinutes") {
            readNumber(value, legacyGrace, 1, maxRestSeconds / secondsInMinute);
        } else if (key == "forceRestSeconds") {
            readNumber(value, graceSeconds, 0, maxRestSeconds);
        } else if (key == "forceRestInMinutes") {
            readNumber(value, graceInMinutes, 0, 1);
        } else if (key == "mainZoom") {
            int zoom = 0;
            readNumber(value, zoom, mainZoomLevels.front(), mainZoomLevels.back());
            if (std::ranges::find(mainZoomLevels, zoom) != mainZoomLevels.end()) settings.mainZoom = zoom;
        } else if (key == "eyeMode") {
            int mode = static_cast<int>(t.eyeMode);
            readNumber(value, mode, 0, 1);
            t.eyeMode = static_cast<EyeMode>(mode);
        } else if (key == "eyeSkipLimit") {
            readNumber(value, t.eyeSkipLimit, 0, maxEyeSkips);
        } else if (key == "partialRest") {
            readFlag(value, settings.partialRest);
        } else if (key == "restText" && value.size() <= 4 * maxRestText) {
            auto text = fromUtf8(std::string(value));
            if (safeText(text, maxRestText)) settings.restText = std::move(text);
        } else if (key == "showEyeCountdown") {
            readFlag(value, settings.showEyeCountdown);
        } else if (key == "widgetEnabled") {
            readFlag(value, settings.widgetEnabled);
        } else if (key == "fullRestTextPercent") {
            readNumber(value, settings.fullRestTextPercent, minRestTextPercent, maxRestTextPercent);
        } else if (key == "partialRestTextPercent") {
            readNumber(value, settings.partialRestTextPercent, minRestTextPercent, maxRestTextPercent);
        } else if (key == "widgetRound") {
            readFlag(value, settings.widgetRound);
        } else if (key == "widgetEye") {
            readFlag(value, settings.widgetEye);
        } else if (key.starts_with("alert")) {
            readPlacement(key.substr(5), value, settings.alert);
        } else if (key.starts_with("rest")) {
            readPlacement(key.substr(4), value, settings.rest);
        } else if (key.starts_with("widget")) {
            readPlacement(key.substr(6), value, settings.widget);
        } else if (key == "opacity") {
            readNumber(value, settings.opacity, 10, 95);
        } else if (key == "imagePath" && value.size() < 4 * 32767) {
            settings.imagePath = fromUtf8(std::string(value));
        }
    }
    settings.eyeRestInMinutes = eyeRestInMinutes == 1 && settings.timing.eyeRestSeconds % secondsInMinute == 0;
    settings.shortRestInMinutes = shortRestInMinutes == 1 && settings.timing.shortRestSeconds % secondsInMinute == 0;
    if (graceSeconds >= 0) {
        settings.timing.forceRestSeconds = graceSeconds;
        settings.forceRestInMinutes = graceInMinutes == 1 && graceSeconds % secondsInMinute == 0;
    } else if (legacyGrace >= 0) {
        settings.timing.forceRestSeconds = legacyGrace * secondsInMinute;
    }
    const Timing defaults;
    if (settings.timing.eyeMin >= settings.timing.eyeMax) {
        settings.timing.eyeMin = defaults.eyeMin;
        settings.timing.eyeMax = defaults.eyeMax;
    }
    if (!settings.widgetRound && !settings.widgetEye) {
        settings.widgetRound = true;
        settings.widgetEye = true;
    }
    if (!validSettings(settings)) {
        settings.imagePath.clear();
    }
    return settings;
}

void saveSettings(const Settings& settings) {
    if (!validSettings(settings)) {
        throw std::invalid_argument("Invalid settings.");
    }
    const auto directory = dataDirectory();
    std::filesystem::create_directories(directory);
    const auto destination = directory / settingsFile;
    wchar_t temporaryName[MAX_PATH]{};
    if (GetTempFileNameW(directory.c_str(), L"fic", 0, temporaryName) == 0) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(),
                                "Cannot create a temporary settings file");
    }

    try {
        std::ofstream stream(std::filesystem::path(temporaryName),
                             std::ios::binary | std::ios::trunc);
        stream.exceptions(std::ios::failbit | std::ios::badbit);
        const auto& t = settings.timing;
        stream << "eyeMin=" << t.eyeMin << '\n'
               << "eyeMax=" << t.eyeMax << '\n'
               << "breakMinutes=" << t.breakMinutes << '\n'
               << "restSeconds=" << t.eyeRestSeconds << '\n'
               << "shortRestSeconds=" << t.shortRestSeconds << '\n'
               << "eyeRestInMinutes=" << settings.eyeRestInMinutes << '\n'
               << "shortRestInMinutes=" << settings.shortRestInMinutes << '\n'
               << "idleMinutes=" << t.idleMinutes << '\n'
               << "skipEyeMinutes=" << t.skipEyeMinutes << '\n'
               << "forceRestSeconds=" << t.forceRestSeconds << '\n'
               << "forceRestInMinutes=" << settings.forceRestInMinutes << '\n'
               << "mainZoom=" << settings.mainZoom << '\n'
               << "eyeMode=" << static_cast<int>(t.eyeMode) << '\n'
               << "eyeSkipLimit=" << t.eyeSkipLimit << '\n'
               << "partialRest=" << settings.partialRest << '\n'
               << "restText=" << toUtf8(settings.restText) << '\n'
               << "showEyeCountdown=" << settings.showEyeCountdown << '\n'
               << "widgetEnabled=" << settings.widgetEnabled << '\n'
               << "fullRestTextPercent=" << settings.fullRestTextPercent << '\n'
               << "partialRestTextPercent=" << settings.partialRestTextPercent << '\n'
               << "widgetRound=" << settings.widgetRound << '\n'
               << "widgetEye=" << settings.widgetEye << '\n'
               << "opacity=" << settings.opacity << '\n'
               << "imagePath=" << toUtf8(settings.imagePath) << '\n';
        writePlacement(stream, "alert", settings.alert);
        writePlacement(stream, "rest", settings.rest);
        writePlacement(stream, "widget", settings.widget);
        stream.close();
        if (!MoveFileExW(temporaryName, destination.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(),
                                    "Cannot replace the settings file");
        }
    } catch (...) {
        DeleteFileW(temporaryName);
        throw;
    }
}

}  // namespace focus
