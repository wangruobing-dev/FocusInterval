#include "settings.h"

#include <windows.h>

#include <charconv>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace focus {
namespace {

constexpr const wchar_t* settingsFile = L"settings.ini";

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
        throw std::runtime_error("Invalid Unicode in image path.");
    }
    std::string result(static_cast<std::size_t>(count), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), length,
                        result.data(), count, nullptr, nullptr);
    return result;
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
           inRange(t.forceRestMinutes, minForceRestMinutes, maxForceRestMinutes) &&
           inRange(settings.opacity, 10, 95) &&
           settings.imagePath.size() < 32767 &&
           settings.imagePath.find_first_of(L"\r\n") == std::wstring::npos &&
           settings.imagePath.find(L'\0') == std::wstring::npos;
}

Settings loadSettings() {
    Settings settings;
    int eyeRestInMinutes = 0;
    int shortRestInMinutes = 0;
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
            readNumber(value, t.forceRestMinutes, minForceRestMinutes, maxForceRestMinutes);
        } else if (key == "opacity") {
            readNumber(value, settings.opacity, 10, 95);
        } else if (key == "imagePath" && value.size() < 4 * 32767) {
            settings.imagePath = fromUtf8(std::string(value));
        }
    }
    settings.eyeRestInMinutes = eyeRestInMinutes == 1 && settings.timing.eyeRestSeconds % secondsInMinute == 0;
    settings.shortRestInMinutes = shortRestInMinutes == 1 && settings.timing.shortRestSeconds % secondsInMinute == 0;
    const Timing defaults;
    if (settings.timing.eyeMin >= settings.timing.eyeMax) {
        settings.timing.eyeMin = defaults.eyeMin;
        settings.timing.eyeMax = defaults.eyeMax;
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
               << "forceRestMinutes=" << t.forceRestMinutes << '\n'
               << "opacity=" << settings.opacity << '\n'
               << "imagePath=" << toUtf8(settings.imagePath) << '\n';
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
