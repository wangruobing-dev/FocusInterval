#include "resource.h"
#include "settings.h"
#include "timer.h"

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <windowsx.h>
#include <wincodec.h>
#include <winhttp.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <utility>
#include <cstdint>
#include <cwchar>
#include <filesystem>
#include <initializer_list>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#ifdef _MSC_VER
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

namespace {

using Microsoft::WRL::ComPtr;
using focus::Reminder;
using focus::State;
using focus::Settings;
using focus::Timer;
using Seconds = std::int64_t;

constexpr wchar_t mainClass[] = L"FocusInterval.Main";
constexpr wchar_t settingsClass[] = L"FocusInterval.Settings";
constexpr wchar_t alertClass[] = L"FocusInterval.Alert";
constexpr wchar_t restClass[] = L"FocusInterval.Rest";
constexpr wchar_t earlyClass[] = L"FocusInterval.EarlyEye";
constexpr wchar_t instanceMutex[] = L"Local\\FocusInterval.Main.1";
constexpr wchar_t startupKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t startupName[] = L"FocusInterval";
constexpr UINT trayMessage = WM_APP + 1;
constexpr UINT showMessage = WM_APP + 2;
constexpr UINT autoStoppedMessage = WM_APP + 3;
constexpr UINT_PTR wakeTimer = 1;
constexpr int toggleId = 101;
constexpr int resetId = 102;
constexpr int settingsId = 103;
constexpr int exitId = 104;
constexpr int showId = 105;
constexpr int restId = 106;
constexpr int aboutId = 107;
constexpr int previewDoneId = 108;
constexpr int skipRestId = 109;
constexpr int earlyRestId = 110;
constexpr int earlyButtonWidth = 122;
constexpr int earlyButtonHeight = 44;
constexpr int firstFieldId = 201;
constexpr int imageModeId = 208;
constexpr int imagePathId = 209;
constexpr int browseId = 210;
constexpr int startupId = 211;
constexpr int saveId = 212;
constexpr int applyId = 213;
constexpr int forceRestId = 214;
constexpr int eyeRestId = 204;
constexpr int shortRestId = 215;
constexpr int eyeRestUnitId = 216;
constexpr int shortRestUnitId = 217;
constexpr int forceRestUnitId = 218;
constexpr int zoomId = 219;
constexpr int previewAlertId = 220;
constexpr int resetAlertId = 221;
constexpr int basePageId = 222;
constexpr int restPageId = 223;
constexpr int eyeModeId = 224;
constexpr int eyeSkipsId = 225;
constexpr int restStyleId = 226;
constexpr int restTextId = 227;
constexpr int restPreviewId = 228;
constexpr int showEyeId = 229;
constexpr int widgetEnabledId = 230;
constexpr int widgetRoundId = 232;
constexpr int widgetEyeId = 233;
constexpr int fullRestTextId = 234;
constexpr int partialRestTextId = 235;
constexpr int widgetFontSize = 12;
constexpr wchar_t settingsPageKey[] = L"FocusInterval.SettingsPage";
constexpr COLORREF sage = RGB(220, 230, 218);
constexpr COLORREF surface = RGB(235, 241, 233);
constexpr COLORREF paper = RGB(246, 248, 243);
constexpr COLORREF ink = RGB(35, 55, 44);
constexpr COLORREF quiet = RGB(74, 96, 82);
constexpr COLORREF outline = RGB(180, 197, 183);
constexpr COLORREF accent = RGB(52, 91, 70);
constexpr COLORREF accentHover = RGB(61, 103, 80);
constexpr COLORREF accentPressed = RGB(41, 74, 56);

struct AlertColors {
    COLORREF background;
    COLORREF text;
    COLORREF button;
    COLORREF hover;
    COLORREF pressed;
};

constexpr AlertColors eyeAlert{RGB(233, 243, 251), RGB(32, 65, 91),
                              RGB(42, 84, 119), RGB(50, 100, 140), RGB(34, 68, 96)};
constexpr AlertColors breakAlert{RGB(255, 239, 222), RGB(96, 49, 27),
                                RGB(138, 66, 36), RGB(157, 78, 43), RGB(113, 53, 29)};

const AlertColors& alertColors(Reminder kind) {
    return kind == Reminder::eye ? eyeAlert : breakAlert;
}

constexpr int settingsWidth = 620;
constexpr int settingsHeight = 480;
constexpr int settingsFooter = 430;
constexpr wchar_t settingsFontKey[] = L"FocusInterval.SettingsFont";

Seconds nowSeconds() {
    return static_cast<Seconds>(GetTickCount64() / 1000);
}

int scaled(int n, UINT dpi) {
    return MulDiv(n, static_cast<int>(dpi), 96);
}

std::wstring timeText(Seconds seconds) {
    const auto magnitude = seconds < 0 ? -seconds : seconds;
    const auto hours = magnitude / 3600;
    const auto minutes = magnitude % 3600 / 60;
    const auto remainder = magnitude % 60;
    wchar_t text[48]{};
    if (hours) {
        std::swprintf(text, std::size(text), L"%ls%02lld:%02lld:%02lld", seconds < 0 ? L"-" : L"",
                   static_cast<long long>(hours), static_cast<long long>(minutes),
                   static_cast<long long>(remainder));
    } else {
        std::swprintf(text, std::size(text), L"%ls%02lld:%02lld", seconds < 0 ? L"-" : L"",
                   static_cast<long long>(minutes), static_cast<long long>(remainder));
    }
    return text;
}

std::wstring modulePath() {
    std::wstring result(32768, L'\0');
    const DWORD size = GetModuleFileNameW(nullptr, result.data(), static_cast<DWORD>(result.size()));
    if (!size || size >= result.size()) return {};
    result.resize(size);
    return result;
}

bool startupEnabled() {
    DWORD type = 0;
    return RegGetValueW(HKEY_CURRENT_USER, startupKey, startupName, RRF_RT_REG_SZ,
                        &type, nullptr, nullptr) == ERROR_SUCCESS;
}

bool writeStartup(bool enable) {
    if (!enable) {
        const auto result = RegDeleteKeyValueW(HKEY_CURRENT_USER, startupKey, startupName);
        return result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND ||
               result == ERROR_PATH_NOT_FOUND;
    }
    const auto path = modulePath();
    if (path.empty()) return false;
    const auto command = L"\"" + path + L"\" --startup";
    return RegSetKeyValueW(HKEY_CURRENT_USER, startupKey, startupName, REG_SZ, command.c_str(),
                          static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

std::wstring controlText(HWND control) {
    const int length = GetWindowTextLengthW(control);
    std::wstring value(length + 1, L'\0');
    GetWindowTextW(control, value.data(), length + 1);
    value.resize(length);
    return value;
}

bool webUrl(std::wstring_view value) {
    return value.starts_with(L"https://") || value.starts_with(L"http://");
}

struct InternetHandle {
    HINTERNET value = nullptr;
    explicit InternetHandle(HINTERNET handle) : value(handle) {}
    ~InternetHandle() { if (value) WinHttpCloseHandle(value); }
    InternetHandle(const InternetHandle&) = delete;
    InternetHandle& operator=(const InternetHandle&) = delete;
    explicit operator bool() const { return value != nullptr; }
};

std::vector<BYTE> downloadImage(const std::wstring& url) {
    URL_COMPONENTS components{};
    components.dwStructSize = sizeof(components);
    components.dwHostNameLength = components.dwUrlPathLength = components.dwExtraInfoLength =
        components.dwUserNameLength = components.dwPasswordLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &components) || !components.dwHostNameLength ||
        components.dwUserNameLength || components.dwPasswordLength) return {};

    const std::wstring host(components.lpszHostName, components.dwHostNameLength);
    std::wstring target = components.dwUrlPathLength
        ? std::wstring(components.lpszUrlPath, components.dwUrlPathLength) : L"/";
    if (components.dwExtraInfoLength) target.append(components.lpszExtraInfo, components.dwExtraInfoLength);
    if (const auto fragment = target.find(L'#'); fragment != std::wstring::npos) target.resize(fragment);

    InternetHandle session(WinHttpOpen(L"FocusInterval/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                       WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) return {};
    WinHttpSetTimeouts(session.value, 2500, 2500, 2500, 2500);
    InternetHandle connection(WinHttpConnect(session.value, host.c_str(), components.nPort, 0));
    if (!connection) return {};
    const DWORD flags = components.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    InternetHandle request(WinHttpOpenRequest(connection.value, L"GET", target.c_str(), nullptr,
                                              WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if (!request || !WinHttpSendRequest(request.value, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                       WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.value, nullptr)) return {};
    DWORD status = 0;
    DWORD size = sizeof(status);
    if (!WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) ||
        status != 200) return {};

    std::vector<BYTE> bytes;
    std::array<BYTE, 8192> buffer{};
    const auto deadline = GetTickCount64() + 5000;
    for (;;) {
        DWORD read = 0;
        if (GetTickCount64() >= deadline ||
            !WinHttpReadData(request.value, buffer.data(), static_cast<DWORD>(buffer.size()), &read)) return {};
        if (!read) return bytes;
        if (bytes.size() + read > 32 * 1024 * 1024) return {};
        bytes.insert(bytes.end(), buffer.begin(), buffer.begin() + read);
    }
}

void fill(HDC dc, RECT bounds, COLORREF color);

struct Image {
    BITMAPINFO info{};
    std::vector<BYTE> pixels;

    bool load(const std::wstring& path) {
        pixels.clear();
        if (path.empty()) return true;
        ComPtr<IWICImagingFactory> factory;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&factory)))) return false;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICStream> stream;
        std::vector<BYTE> bytes;
        if (webUrl(path)) {
            bytes = downloadImage(path);
            if (bytes.empty() || FAILED(factory->CreateStream(&stream)) ||
                FAILED(stream->InitializeFromMemory(bytes.data(), static_cast<DWORD>(bytes.size()))) ||
                FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand,
                                                        &decoder))) return false;
        } else if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                            WICDecodeMetadataCacheOnDemand, &decoder))) {
            return false;
        }
        ComPtr<IWICBitmapFrameDecode> frame;
        UINT width = 0;
        UINT height = 0;
        if (FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&width, &height)) ||
            !width || !height) return false;

        ComPtr<IWICBitmapScaler> scaler;
        IWICBitmapSource* source = frame.Get();
        const UINT longest = (std::max)(width, height);
        if (longest > 2560) {
            width = (std::max)(1u, static_cast<UINT>(static_cast<std::uint64_t>(width) * 2560 / longest));
            height = (std::max)(1u, static_cast<UINT>(static_cast<std::uint64_t>(height) * 2560 / longest));
            if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
                FAILED(scaler->Initialize(source, width, height, WICBitmapInterpolationModeFant))) return false;
            source = scaler.Get();
        }

        ComPtr<IWICFormatConverter> converter;
        if (FAILED(factory->CreateFormatConverter(&converter)) ||
            FAILED(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                         nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
        const UINT stride = width * 4;
        const UINT length = stride * height;
        pixels.resize(length);
        if (FAILED(converter->CopyPixels(nullptr, stride, length, pixels.data()))) {
            pixels.clear();
            return false;
        }
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = static_cast<LONG>(width);
        info.bmiHeader.biHeight = -static_cast<LONG>(height);
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        return true;
    }

    void paint(HDC dc, const RECT& bounds) const {
        const LONG width = bounds.right;
        const LONG height = bounds.bottom;
        if (width <= 0 || height <= 0) return;

        if (!pixels.empty()) {
            const LONG sourceWidth = info.bmiHeader.biWidth;
            const LONG sourceHeight = -info.bmiHeader.biHeight;
            const double scale = (std::max)(double(width) / sourceWidth, double(height) / sourceHeight);
            const int drawnWidth = static_cast<int>(sourceWidth * scale + 0.5);
            const int drawnHeight = static_cast<int>(sourceHeight * scale + 0.5);
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, nullptr);
            StretchDIBits(dc, (width - drawnWidth) / 2, (height - drawnHeight) / 2, drawnWidth, drawnHeight,
                          0, 0, sourceWidth, sourceHeight, pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY);
            return;
        }

        fill(dc, bounds, sage);
    }
};

HFONT createTextFont(int size, bool bold) {
    return CreateFontW(-size, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
}

void textAt(HDC dc, std::wstring_view value, RECT bounds, int size, bool bold, COLORREF color,
            UINT alignment = DT_CENTER | DT_VCENTER | DT_SINGLELINE) {
    const auto font = createTextFont(size, bold);
    const auto old = font ? SelectObject(dc, font) : nullptr;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, value.data(), static_cast<int>(value.size()), &bounds, alignment | DT_NOPREFIX);
    if (font) {
        SelectObject(dc, old);
        DeleteObject(font);
    }
}

void fill(HDC dc, RECT bounds, COLORREF color) {
    const auto brush = CreateSolidBrush(color);
    if (brush) {
        FillRect(dc, &bounds, brush);
        DeleteObject(brush);
    }
}

void rounded(HDC dc, RECT bounds, int diameter, COLORREF color, COLORREF border) {
    const auto brush = GetStockObject(DC_BRUSH);
    const auto pen = GetStockObject(DC_PEN);
    const auto oldBrush = SelectObject(dc, brush);
    const auto oldPen = SelectObject(dc, pen);
    const auto oldColor = SetDCBrushColor(dc, color);
    const auto oldBorder = SetDCPenColor(dc, border);
    RoundRect(dc, bounds.left, bounds.top, bounds.right, bounds.bottom, diameter, diameter);
    SetDCBrushColor(dc, oldColor);
    SetDCPenColor(dc, oldBorder);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
}

LRESULT CALLBACK mainProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK settingsProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK alertProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK restProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK earlyProc(HWND, UINT, WPARAM, LPARAM);

enum class PopupKind { reminder, reminderPreview, restPreview, widget };

struct AlertGesture {
    explicit AlertGesture(PopupKind type = PopupKind::reminder) : kind(type) {}

    bool preview() const { return kind == PopupKind::reminderPreview || kind == PopupKind::restPreview; }
    bool widget() const { return kind == PopupKind::widget; }

    PopupKind kind;
    bool active = false;
    bool moved = false;
    bool onButton = false;
    int edges = 0;
    POINT origin{};
    RECT bounds{};
    focus::AlertPlacement placement;
};

struct Application {
    HINSTANCE instance;
    HWND window = nullptr;
    HWND settingsWindow = nullptr;
    HWND alertWindow = nullptr;
    HWND previewWindow = nullptr;
    AlertGesture alertGesture;
    AlertGesture previewGesture{PopupKind::reminderPreview};
    AlertGesture restPreviewGesture{PopupKind::restPreview};
    AlertGesture widgetGesture{PopupKind::widget};
    HWND restPreviewWindow = nullptr;
    HWND widgetWindow = nullptr;
    std::wstring measuredWidgetText;
    int widgetWidth = 0;
    int shownWidgetWidth = 0;
    HWND earlyWindow = nullptr;
    bool restSettingsPage = false;
    std::optional<focus::AlertPlacement> editedRest;
    std::optional<focus::AlertPlacement> editedAlert;
    bool shownGraceInMinutes = true;
    bool aboutOpen = false;
    std::vector<HWND> restWindows;
    Settings settings;
    std::mt19937 random{std::random_device{}()};
    Timer timer;
    Image background;
    bool backgroundLoaded = false;
    bool trayActive = false;
    bool trayVersion4 = false;
    Reminder shownReminder = Reminder::none;
    State shownState = State::paused;
    UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    explicit Application(HINSTANCE handle)
        : instance(handle), settings(focus::loadSettings()),
          timer(settings.timing, [this](int low, int high) {
              return std::uniform_int_distribution<int>(low, high)(random);
          }) {
        timer.reset(settings.timing, nowSeconds());
    }

    void ensureBackground() {
        if (backgroundLoaded) return;
        backgroundLoaded = true;
        background.load(settings.imagePath);
    }

    void show() {
        ensureBackground();
        if (IsIconic(window)) {
            ShowWindow(window, SW_RESTORE);
        }
        // Startup launchers can override the first ShowWindow call.
        SetWindowPos(window, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_SHOWWINDOW);
        SetForegroundWindow(settingsWindow ? settingsWindow : window);
    }

    bool updateStartupAndSettings(const Settings& edited, bool startup) {
        const bool before = startupEnabled();
        if (before != startup && !writeStartup(startup)) {
            MessageBoxW(settingsWindow, L"无法更改登录自启，请检查 Windows 设置。", L"FocusInterval",
                        MB_OK | MB_ICONERROR);
            return false;
        }
        try {
            focus::saveSettings(edited);
        } catch (...) {
            if (before != startup && !writeStartup(before)) {
                MessageBoxW(settingsWindow, L"保存失败，无法恢复原来的登录自启状态。", L"FocusInterval",
                            MB_OK | MB_ICONERROR);
                return false;
            }
            MessageBoxW(settingsWindow, L"无法保存设置。", L"FocusInterval", MB_OK | MB_ICONERROR);
            return false;
        }
        return true;
    }

    NOTIFYICONDATAW trayData(UINT flags) const {
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof(data);
        data.hWnd = window;
        data.uID = 1;
        data.uFlags = flags;
        return data;
    }

    bool addTray() {
        auto data = trayData(NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_SHOWTIP);
        data.uCallbackMessage = trayMessage;
        data.hIcon = reinterpret_cast<HICON>(GetClassLongPtrW(window, GCLP_HICONSM));
        lstrcpynW(data.szTip, L"FocusInterval", static_cast<int>(std::size(data.szTip)));
        trayActive = Shell_NotifyIconW(NIM_ADD, &data) != FALSE;
        data.uVersion = NOTIFYICON_VERSION_4;
        trayVersion4 = trayActive && Shell_NotifyIconW(NIM_SETVERSION, &data);
        return trayActive;
    }

    void notify(const wchar_t* title, const wchar_t* body) const {
        if (!trayActive) return;
        auto data = trayData(NIF_INFO);
        lstrcpynW(data.szInfoTitle, title, static_cast<int>(std::size(data.szInfoTitle)));
        lstrcpynW(data.szInfo, body, static_cast<int>(std::size(data.szInfo)));
        data.dwInfoFlags = NIIF_INFO;
        Shell_NotifyIconW(NIM_MODIFY, &data);
    }

    void closeAlert() {
        if (alertWindow) DestroyWindow(alertWindow);
    }

    void showAlert(Reminder kind);
    void showAlertPreview();
    void showRestPreview();
    void updateFloatingWindows(Seconds now);
    void skipEyeFrom(HWND source);
    bool restCanSkip(Seconds now) const;
    void beginAlertRest(HWND source);
    void openAbout();
    UINT preferredMainDpi(HWND target) const;
    UINT mainDpi(HWND target) const;
    void sizeMain() const;
    void showRest();
    bool partialRestWindow = false;
    void update();
    void openSettings();
    void acceptSettings(bool apply);

    void layoutMain() const {
        RECT bounds{};
        GetClientRect(window, &bounds);
        const auto dpi = mainDpi(window);
        const int width = scaled(105, dpi);
        const int gap = scaled(12, dpi);
        const int x = (bounds.right - (width * 3 + gap * 2)) / 2;
        for (int i = 0; i < 3; ++i) {
            MoveWindow(GetDlgItem(window, toggleId + i), x + i * (width + gap), scaled(30, dpi),
                       width, scaled(42, dpi), TRUE);
        }
    }

    void closeRest() {
        for (auto overlay : restWindows) DestroyWindow(overlay);
        restWindows.clear();
    }

    void schedule(Seconds now) const {
        KillTimer(window, wakeTimer);
        auto wake = timer.nextWake(now);
        if ((((IsWindowVisible(window) && !IsIconic(window)) || widgetWindow) && timer.state() == State::running) ||
            !restWindows.empty()) {
            if (!wake || *wake > now + 1) wake = now + 1;
        }
        if (wake) {
            const Seconds until = (std::max)(Seconds{0}, *wake - now);
            const Seconds milliseconds = until * 1000 - static_cast<Seconds>(GetTickCount64() % 1000);
            SetTimer(window, wakeTimer, static_cast<UINT>(std::clamp(milliseconds, Seconds{10},
                                                                    Seconds{USER_TIMER_MAXIMUM})),
                     nullptr);
        }
    }
};

Application* app = nullptr;

int restTextPercent(HWND window, int id, int fallback) {
    const auto slider = GetDlgItem(window, id);
    return slider ? static_cast<int>(SendMessageW(slider, TBM_GETPOS, 0, 0)) : fallback;
}

std::optional<int> shownEyeSkips(Reminder kind) {
    if (kind != Reminder::eye || app->settings.timing.eyeSkipLimit == 0) return std::nullopt;
    return app->timer.eyeSkipsLeft(nowSeconds());
}

void drawEyeSkips(HDC dc, const RECT& bounds, UINT dpi, int count, COLORREF color) {
    textAt(dc, L"本轮剩余 " + std::to_wstring(count) + L" 次", bounds, scaled(10, dpi), false, color);
}

UINT restTextDpi(HWND window, bool partial, bool preview = false) {
    int percent = partial ? app->settings.partialRestTextPercent : app->settings.fullRestTextPercent;
    if (preview && app->settingsWindow) {
        percent = restTextPercent(app->settingsWindow, partialRestTextId, percent);
    }
    RECT bounds{};
    GetClientRect(window, &bounds);
    const bool hasSkipLabel = !preview && shownEyeSkips(app->timer.restKind()).has_value();
    const int minHeight = partial ? (hasSkipLabel ? 142 : 132) : (hasSkipLabel ? 350 : 325);
    return std::max(1, std::min({MulDiv(GetDpiForWindow(window), percent, 100),
                               MulDiv(bounds.right, 96, partial ? 170 : 430),
                               MulDiv(bounds.bottom, 96, minHeight)}));
}


UINT Application::preferredMainDpi(HWND target) const {
    const auto dpi = GetDpiForWindow(target);
    const auto requested = MulDiv(dpi, settings.mainZoom, 100);
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST), &monitor)) return requested;
    const auto& work = monitor.rcWork;
    return std::max(1, std::min({requested, MulDiv(work.right - work.left, 96, 445),
                               MulDiv(work.bottom - work.top, 96, 370)}));
}

UINT Application::mainDpi(HWND target) const {
    RECT bounds{};
    GetClientRect(target, &bounds);
    return std::max(1, std::min({static_cast<int>(preferredMainDpi(target)),
        MulDiv(bounds.right, 96, 365), MulDiv(bounds.bottom, 96, 285)}));
}

void Application::sizeMain() const {
    if (IsZoomed(window) || IsIconic(window)) return;
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) return;
    RECT bounds{};
    GetWindowRect(window, &bounds);
    const auto& work = monitor.rcWork;
    const auto dpi = preferredMainDpi(window);
    const LONG width = std::min<LONG>(scaled(760, dpi), work.right - work.left);
    const LONG height = std::min<LONG>(scaled(520, dpi), work.bottom - work.top);
    const LONG x = std::clamp(bounds.left, work.left, work.right - width);
    const LONG y = std::clamp(bounds.top, work.top, work.bottom - height);
    SetWindowPos(window, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}


HWND control(HWND owner, const wchar_t* kind, const wchar_t* title, DWORD style, int id,
             int x, int y, int width, int height, DWORD extended = 0) {
    const auto dpi = GetDpiForWindow(owner);
    auto child = CreateWindowExW(extended, kind, title, WS_CHILD | WS_VISIBLE | style, scaled(x, dpi),
                                 scaled(y, dpi), scaled(width, dpi), scaled(height, dpi), owner,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), app->instance, nullptr);
    SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    return child;
}


LRESULT CALLBACK buttonAppearance(HWND button, UINT message, WPARAM wp, LPARAM lp,
                                   UINT_PTR id, DWORD_PTR hovered) {
    if (message == WM_MOUSEMOVE && !hovered) {
        TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, button, 0};
        if (TrackMouseEvent(&tracking)) {
            SetWindowSubclass(button, buttonAppearance, id, 1);
            InvalidateRect(button, nullptr, FALSE);
        }
    } else if (message == WM_MOUSELEAVE) {
        SetWindowSubclass(button, buttonAppearance, id, 0);
        InvalidateRect(button, nullptr, FALSE);
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(button, buttonAppearance, id);
    }
    return DefSubclassProc(button, message, wp, lp);
}

HWND roundedButton(HWND owner, const wchar_t* title, int id, int x, int y, int width, int height,
                   DWORD style = WS_TABSTOP) {
    const auto button = control(owner, L"BUTTON", title, style | BS_OWNERDRAW, id, x, y, width, height);
    if (button) SetWindowSubclass(button, buttonAppearance, 1, 0);
    return button;
}

UINT alertDpi(HWND window);

bool paintButton(HWND parent, const DRAWITEMSTRUCT& item) {
    if (item.CtlType != ODT_BUTTON || (GetWindowLongPtrW(item.hwndItem, GWL_STYLE) & BS_TYPEMASK) != BS_OWNERDRAW) {
        return false;
    }
    const bool onMain = parent == app->window;
    const bool onRest = item.CtlID == skipRestId && parent != app->alertWindow;
    const bool restPreview = item.CtlID == previewDoneId &&
        GetWindowLongPtrW(parent, GWLP_USERDATA) == reinterpret_cast<LONG_PTR>(&app->restPreviewGesture);
    const bool onAlert = item.CtlID == restId || item.CtlID == previewDoneId ||
                         (item.CtlID == skipRestId && !onRest);
    auto dpi = GetDpiForWindow(parent);
    if (onMain) dpi = app->mainDpi(parent);
    else if (onRest || restPreview) dpi = restTextDpi(parent, restPreview || app->partialRestWindow, restPreview);
    else if (onAlert) dpi = alertDpi(parent);
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool down = (item.itemState & ODS_SELECTED) != 0;
    DWORD_PTR hovered = 0;
    GetWindowSubclass(item.hwndItem, buttonAppearance, 1, &hovered);
    const bool selectedPage = item.CtlID == static_cast<UINT>(app->restSettingsPage ? restPageId : basePageId);
    const bool primary = item.CtlID == toggleId || item.CtlID == saveId || item.CtlID == restId ||
                         item.CtlID == previewDoneId || selectedPage;
    const auto* reminderColors = item.CtlID == restId || (item.CtlID == skipRestId && parent == app->alertWindow)
        ? &alertColors(app->shownReminder) : item.CtlID == previewDoneId && !restPreview ? &breakAlert : nullptr;
    if (onMain) {
        POINT origin{};
        MapWindowPoints(item.hwndItem, parent, &origin, 1);
        RECT background{};
        GetClientRect(parent, &background);
        const auto saved = SaveDC(item.hDC);
        if (saved) {
            SetViewportOrgEx(item.hDC, -origin.x, -origin.y, nullptr);
            app->background.paint(item.hDC, background);
            RestoreDC(item.hDC, saved);
        }
    } else {
        const bool onSettingsCard = item.CtlID == browseId || item.CtlID == previewAlertId ||
                                    item.CtlID == resetAlertId || item.CtlID == restPreviewId;
        const auto under = (onRest || restPreview) ? accentPressed :
                           reminderColors ? reminderColors->background : onSettingsCard ? paper : surface;
        fill(item.hDC, item.rcItem, under);
    }

    const auto primaryColor = reminderColors
        ? (down ? reminderColors->pressed : hovered ? reminderColors->hover : reminderColors->button)
        : (down ? accentPressed : hovered ? accentHover : accent);
    const auto color = disabled ? surface
                     : primary ? primaryColor
                               : (down ? sage : hovered ? surface : paper);
    const auto border = primary && !disabled ? color : outline;
    const auto label = disabled ? quiet : primary ? paper : ink;
    rounded(item.hDC, item.rcItem, scaled(16, dpi), color, border);
    if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) {
        RECT focus = item.rcItem;
        InflateRect(&focus, -scaled(4, dpi), -scaled(4, dpi));
        rounded(item.hDC, focus, scaled(10, dpi), color, primary ? paper : accent);
    }
    textAt(item.hDC, controlText(item.hwndItem), item.rcItem, scaled(14, dpi), primary, label);
    return true;
}

MONITORINFOEXW monitorInfo(HMONITOR monitor) {
    MONITORINFOEXW info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    return info;
}

std::wstring monitorIdentity(const MONITORINFOEXW& info) {
    DISPLAY_DEVICEW display{sizeof(display)};
    if (EnumDisplayDevicesW(info.szDevice, 0, &display, EDD_GET_DEVICE_INTERFACE_NAME) && *display.DeviceID) {
        return display.DeviceID;
    }
    return info.szDevice;
}

UINT monitorDpi(HMONITOR monitor) {
    UINT x = 0, y = 0;
    return SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y)) ? x : GetDpiForSystem();
}

struct MonitorSearch {
    const std::wstring& device;
    HMONITOR found = nullptr;
};

BOOL CALLBACK matchMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
    auto& search = *reinterpret_cast<MonitorSearch*>(data);
    if (search.device != monitorIdentity(monitorInfo(monitor))) return TRUE;
    search.found = monitor;
    return FALSE;
}

SIZE alertSize(const focus::AlertPlacement& placement, UINT dpi, const RECT& work) {
    return SIZE{std::min<LONG>(scaled(placement.width, dpi), work.right - work.left),
                std::min<LONG>(scaled(placement.height, dpi), work.bottom - work.top)};
}

RECT alertBounds(const focus::AlertPlacement& placement, int fallbackX = focus::alertPositionScale,
                 int fallbackY = focus::alertPositionScale) {
    MonitorSearch search{placement.monitor};
    if (!placement.monitor.empty()) {
        EnumDisplayMonitors(nullptr, nullptr, matchMonitor, reinterpret_cast<LPARAM>(&search));
    }
    const auto monitor = search.found ? search.found : MonitorFromWindow(app->window, MONITOR_DEFAULTTONEAREST);
    const auto work = monitorInfo(monitor).rcWork;
    const auto dpi = monitorDpi(monitor);
    const auto size = alertSize(placement, dpi, work);
    const LONG spareX = work.right - work.left - size.cx;
    const LONG spareY = work.bottom - work.top - size.cy;
    const auto gap = scaled(12, dpi);
    const auto offset = [&](LONG spare, int position, int fallback) -> LONG {
        if (search.found) return MulDiv(spare, position, focus::alertPositionScale);
        if (fallback == 0) return std::min<LONG>(spare, gap);
        if (fallback == focus::alertPositionScale) return std::max<LONG>(0, spare - gap);
        return MulDiv(spare, fallback, focus::alertPositionScale);
    };
    const LONG x = offset(spareX, placement.x, fallbackX);
    const LONG y = offset(spareY, placement.y, fallbackY);
    return RECT{work.left + x, work.top + y, work.left + x + size.cx, work.top + y + size.cy};
}

void moveAlert(HWND window, const RECT& bounds) {
    SetWindowPos(window, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                 bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

RECT popupBounds(PopupKind kind, const focus::AlertPlacement& placement) {
    if (kind == PopupKind::restPreview) {
        return alertBounds(placement, focus::alertPositionScale / 2, focus::alertPositionScale / 2);
    }
    if (kind == PopupKind::widget) return alertBounds(placement, focus::alertPositionScale, 0);
    return alertBounds(placement);
}

HWND createAlert(AlertGesture& state, const focus::AlertPlacement& placement) {
    const auto bounds = popupBounds(state.kind, placement);
    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (state.preview() ? 0 : WS_EX_NOACTIVATE);
    const auto title = state.kind == PopupKind::restPreview ? L"调整局部休息窗口" :
                       state.widget() ? L"FocusInterval 悬浮窗" :
                       state.preview() ? L"调整提醒弹窗" : L"FocusInterval 提醒";
    return CreateWindowExW(exStyle, alertClass, title, WS_POPUP | WS_BORDER | WS_CLIPCHILDREN,
        bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
        state.preview() ? app->settingsWindow : nullptr, nullptr, app->instance, &state);
}

void Application::showAlert(Reminder kind) {
    closeAlert();
    alertWindow = createAlert(alertGesture, settings.alert);
    if (alertWindow) {
        ShowWindow(alertWindow, SW_SHOWNOACTIVATE);
        return;
    }

    if (kind == Reminder::eye) {
        notify(L"闭眼提醒", L"该闭眼休息一下了。");
    } else {
        notify(L"小休提醒", L"小休时间到了。");
    }
}

void Application::showAlertPreview() {
    if (!previewWindow) {
        previewWindow = createAlert(previewGesture, editedAlert ? *editedAlert : settings.alert);
    }
    if (previewWindow) {
        ShowWindow(previewWindow, SW_SHOW);
        SetForegroundWindow(previewWindow);
        SetFocus(GetDlgItem(previewWindow, previewDoneId));
    } else {
        MessageBoxW(settingsWindow, L"无法显示提醒弹窗预览。", L"FocusInterval", MB_OK | MB_ICONERROR);
    }
}

void Application::showRestPreview() {
    if (!restPreviewWindow) {
        restPreviewWindow = createAlert(restPreviewGesture, editedRest ? *editedRest : settings.rest);
    }
    if (restPreviewWindow) {
        ShowWindow(restPreviewWindow, SW_SHOW);
        SetForegroundWindow(restPreviewWindow);
        SetFocus(GetDlgItem(restPreviewWindow, previewDoneId));
    } else {
        MessageBoxW(settingsWindow, L"无法显示局部休息预览。", L"FocusInterval", MB_OK | MB_ICONERROR);
    }
}

bool Application::restCanSkip(Seconds now) const {
    return timer.restKind() == Reminder::eye && timer.eyeSkipsLeft(now) > 0;
}

void Application::skipEyeFrom(HWND source) {
    const auto event = timer.eyeEvent();
    const bool fromAlert = source == alertWindow && shownReminder == Reminder::eye;
    const bool fromRest = std::ranges::find(restWindows, source) != restWindows.end() && restCanSkip(nowSeconds());
    if (!fromAlert && !fromRest) return;
    const auto now = nowSeconds();
    timer.advance(now);
    if ((fromAlert && timer.reminder() == Reminder::eye) || (fromRest && timer.restKind() == Reminder::eye)) {
        timer.skipEyeRest(now, event);
    }
    update();
}

void Application::beginAlertRest(HWND source) {
    const auto previous = shownReminder;
    update();
    if (source != alertWindow || previous == Reminder::none || timer.reminder() != previous) return;
    timer.startRest(nowSeconds());
    update();
}

constexpr wchar_t aboutContent[] = L"版本 " FOCUSINTERVAL_VERSION L"\n"
    L"作者：王若冰\n"
    L"联系邮箱：<a href=\"mailto:breeze3306@163.com\">breeze3306@163.com</a>\n\n"
    L"<a href=\"https://github.com/wangruobing-dev/FocusInterval\">GitHub 项目仓库</a>\n"
    L"<a href=\"https://www.bilibili.com/zh-Hans/video/BV1naLozQEBq/\">灵感来源 · 为什么我能每天学习10小时</a>";

HRESULT CALLBACK aboutLink(HWND window, UINT message, WPARAM, LPARAM param, LONG_PTR) {
    if (message == TDN_HYPERLINK_CLICKED) {
        const auto url = reinterpret_cast<const wchar_t*>(param);
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(window, L"open", url, nullptr, nullptr, SW_SHOWNORMAL)) <= 32) {
            MessageBoxW(window, L"无法打开链接，请检查 Windows 默认应用设置。", L"FocusInterval", MB_OK | MB_ICONWARNING);
        }
    }
    return S_OK;
}

void Application::openAbout() {
    if (aboutOpen) return;
    TASKDIALOGCONFIG dialog{sizeof(dialog)};
    dialog.hwndParent = settingsWindow ? settingsWindow : window;
    dialog.hInstance = instance;
    dialog.dwFlags = TDF_ENABLE_HYPERLINKS | TDF_ALLOW_DIALOG_CANCELLATION;
    dialog.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    dialog.pszWindowTitle = L"关于 FocusInterval";
    dialog.pszMainIcon = MAKEINTRESOURCEW(IDI_FOCUSINTERVAL);
    dialog.pszMainInstruction = L"FocusInterval";
    dialog.pszContent = aboutContent;
    dialog.pfCallback = aboutLink;
    aboutOpen = true;
    const auto result = TaskDialogIndirect(&dialog, nullptr, nullptr, nullptr);
    aboutOpen = false;
    if (FAILED(result)) {
        MessageBoxW(dialog.hwndParent, L"无法打开关于窗口。", L"FocusInterval", MB_OK | MB_ICONERROR);
    }
}

BOOL CALLBACK createRestWindow(HMONITOR monitor, HDC, LPRECT, LPARAM param) {
    auto& application = *reinterpret_cast<Application*>(param);
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return TRUE;
    const auto& bounds = info.rcMonitor;
    const auto overlay = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        restClass, L"FocusInterval 休息中", WS_POPUP | WS_CLIPCHILDREN, bounds.left, bounds.top,
        bounds.right - bounds.left, bounds.bottom - bounds.top, nullptr, nullptr,
        application.instance, nullptr);
    if (overlay) {
        application.restWindows.push_back(overlay);
        SetWindowPos(overlay, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE |
                     SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
    }
    return TRUE;
}

void Application::showRest() {
    if (!restWindows.empty()) return;
    partialRestWindow = settings.partialRest;
    if (partialRestWindow) {
        const auto bounds = popupBounds(PopupKind::restPreview, settings.rest);
        const auto local = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            restClass, L"FocusInterval 局部休息", WS_POPUP | WS_BORDER | WS_CLIPCHILDREN,
            bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
            nullptr, nullptr, instance, nullptr);
        if (local) {
            restWindows.push_back(local);
            ShowWindow(local, SW_SHOWNOACTIVATE);
            return;
        }
        partialRestWindow = false;
    }
    const auto monitor = MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
    EnumDisplayMonitors(nullptr, nullptr, createRestWindow, reinterpret_cast<LPARAM>(this));
    const auto active = std::find_if(restWindows.begin(), restWindows.end(), [&](HWND overlay) {
        return MonitorFromWindow(overlay, MONITOR_DEFAULTTONULL) == monitor;
    });
    if (active != restWindows.end()) {
        SetWindowPos(*active, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(*active);
    }
}

RECT timerPanel(const RECT& bounds, UINT dpi);
void layoutAlert(HWND window, const AlertGesture& gesture);
void layoutRest(HWND window);
focus::AlertPlacement widgetPlacement();
void repositionPopup(HWND window, const AlertGesture& gesture);

void Application::update() {
    auto now = nowSeconds();
    timer.advance(now);
    const State current = timer.state();
    const Reminder pending = timer.reminder();
    if (pending != shownReminder) {
        shownReminder = pending;
        if (pending == Reminder::none) closeAlert();
        else {
            shownGraceInMinutes = settings.forceRestInMinutes;
            showAlert(pending);
        }
    }
    if (current == State::resting) {
        showRest();
        for (auto overlay : restWindows) {
            if (partialRestWindow) {
                InvalidateRect(overlay, nullptr, FALSE);
            } else {
                RECT area{};
                GetClientRect(overlay, &area);
                const auto dpi = restTextDpi(overlay, false);
                const LONG center = area.bottom / 2;
                area.top = center - scaled(12, dpi);
                area.bottom = center + scaled(78, dpi);
                InvalidateRect(overlay, &area, FALSE);
            }
        }
    } else if (!restWindows.empty()) {
        closeRest();
    }

    if (current != shownState) {
        shownState = current;
        const auto button = GetDlgItem(window, toggleId);
        SetWindowTextW(button, current == State::running ? L"暂停" : L"开始");
        EnableWindow(button, current != State::resting);
        EnableWindow(GetDlgItem(window, resetId), current != State::resting);
    }
    if (IsWindowVisible(window) && !IsIconic(window)) {
        RECT bounds{};
        GetClientRect(window, &bounds);
        const auto panel = timerPanel(bounds, mainDpi(window));
        InvalidateRect(window, &panel, FALSE);
    }
    if (timer.takeAutoStopped()) {
        PostMessageW(window, autoStoppedMessage, 0, 0);
    }
    updateFloatingWindows(now);
    now = nowSeconds();
    schedule(now);
}

struct FieldLayout {
    int id, x, y, width;
    const wchar_t* label;
    const wchar_t* unit;
    int unitId = 0;
};

constexpr std::array settingsRows{
    FieldLayout{201, 244, 112, 60, L"闭眼提醒最短间隔", L"分钟"},
    FieldLayout{202, 244, 150, 60, L"闭眼提醒最长间隔", L"分钟"},
    FieldLayout{207, 244, 188, 60, L"临近小休时跳过闭眼提醒", L"分钟"},
    FieldLayout{203, 244, 226, 60, L"小休间隔", L"分钟"},
    FieldLayout{eyeRestId, 244, 262, 45, L"间隔休息时长", L"", eyeRestUnitId},
    FieldLayout{shortRestId, 244, 296, 45, L"小休时长", L"", shortRestUnitId},
    FieldLayout{forceRestId, 244, 330, 45, L"未处理提醒后自动开始休息", L"", forceRestUnitId},
    FieldLayout{205, 244, 364, 60, L"无操作自动停止", L"分钟"},
    FieldLayout{206, 490, 110, 64, L"不透明度", L"%"},
};
constexpr FieldLayout pathField{imagePathId, 393, 200, 119, L"", L""};

struct RestDurationField {
    int valueId;
    int unitId;
    int focus::Timing::*seconds;
    bool Settings::*inMinutes;
    int minimum = 1;
};

constexpr std::array restDurationFields{
    RestDurationField{eyeRestId, eyeRestUnitId, &focus::Timing::eyeRestSeconds, &Settings::eyeRestInMinutes},
    RestDurationField{shortRestId, shortRestUnitId, &focus::Timing::shortRestSeconds, &Settings::shortRestInMinutes},
    RestDurationField{forceRestId, forceRestUnitId, &focus::Timing::forceRestSeconds, &Settings::forceRestInMinutes, 0},
};

template <typename SettingsType>
auto numberFields(SettingsType& settings) {
    return std::array{
        std::pair{201, &settings.timing.eyeMin}, std::pair{202, &settings.timing.eyeMax},
        std::pair{203, &settings.timing.breakMinutes}, std::pair{205, &settings.timing.idleMinutes},
        std::pair{206, &settings.opacity}, std::pair{207, &settings.timing.skipEyeMinutes},
    };
}

RECT box(UINT dpi, int left, int top, int right, int bottom) {
    return RECT{scaled(left, dpi), scaled(top, dpi), scaled(right, dpi), scaled(bottom, dpi)};
}

void updateSettingsFont(HWND window, UINT dpi) {
    const auto font = CreateFontW(-scaled(14, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    if (!font) return;
    const auto previous = GetPropW(window, settingsFontKey);
    if (!SetPropW(window, settingsFontKey, font)) {
        DeleteObject(font);
        return;
    }
    for (HWND child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    SendDlgItemMessageW(window, imageModeId, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), scaled(25, dpi));
    for (const auto& field : restDurationFields) {
        SendDlgItemMessageW(window, field.unitId, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), scaled(25, dpi));
    }
    SendDlgItemMessageW(window, zoomId, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), scaled(25, dpi));
    if (previous) DeleteObject(previous);
}

HWND settingsEdit(HWND window, const FieldLayout& row, DWORD style) {
    return control(window, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | style,
                   row.id, row.x + 9, row.y + 6, row.width - 18, 20);
}

void selectSettingsPage(HWND window, bool advanced) {
    app->restSettingsPage = advanced;
    for (auto child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        const auto page = reinterpret_cast<INT_PTR>(GetPropW(child, settingsPageKey));
        if (page != 0) ShowWindow(child, (page == 2) == advanced ? SW_SHOW : SW_HIDE);
    }
    InvalidateRect(window, nullptr, TRUE);
    for (const auto id : {basePageId, restPageId}) {
        if (const auto button = GetDlgItem(window, id)) InvalidateRect(button, nullptr, FALSE);
    }
}

HWND settingsCombo(HWND window, int id, int x, int y, int width, std::initializer_list<const wchar_t*> options) {
    const auto combo = control(window, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST,
                               id, x, y, width, 145);
    for (const auto* option : options) SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(option));
    return combo;
}

void createRestSettingsControls(HWND window) {
    const auto label = [&](const wchar_t* title, int x, int y, int width) {
        control(window, L"STATIC", title, SS_NOPREFIX | SS_CENTERIMAGE, 0, x, y, width, 24);
    };
    const auto check = [&](const wchar_t* title, int id, int y) {
        control(window, L"BUTTON", title, WS_TABSTOP | BS_AUTOCHECKBOX, id, 393, y, 185, 25);
    };
    settingsCombo(window, eyeModeId, 41, 115, 303, {L"模式一 · 提前自选", L"模式二 · 随机提醒"});
    label(L"每轮可跳过闭眼休息", 41, 158, 170);
    const auto skips = control(window, L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
                               eyeSkipsId, 229, 158, 66, 25);
    SendMessageW(skips, EM_SETLIMITTEXT, 2, 0);
    label(L"次", 305, 158, 35);
    label(L"休息窗口", 41, 209, 124);
    settingsCombo(window, restStyleId, 179, 207, 165, {L"全屏", L"局部"});
    label(L"局部窗口提示文字", 41, 249, 265);
    const auto input = control(window, L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
                               restTextId, 41, 278, 303, 29);
    SendMessageW(input, EM_SETLIMITTEXT, focus::maxRestText, 0);
    SendMessageW(input, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"留空使用默认提示"));
    roundedButton(window, L"预览并调整局部窗口", restPreviewId, 41, 341, 170, 35);
    check(L"启用桌面悬浮窗", widgetEnabledId, 114);
    check(L"本轮倒计时", widgetRoundId, 146);
    check(L"下次闭眼提醒", widgetEyeId, 178);
    const auto textSlider = [&](const wchar_t* title, int id, int y) {
        label(title, 393, y, 58);
        const auto slider = control(window, TRACKBAR_CLASSW, title, WS_TABSTOP | TBS_NOTICKS,
                                    id, 452, y, 86, 25);
        SendMessageW(slider, TBM_SETRANGEMIN, FALSE, focus::minRestTextPercent);
        SendMessageW(slider, TBM_SETRANGEMAX, TRUE, focus::maxRestTextPercent);
    };
    textSlider(L"全屏休息", fullRestTextId, 282);
    textSlider(L"局部休息", partialRestTextId, 314);
    check(L"主窗口显示下次闭眼提醒", showEyeId, 373);
}

void paintSettings(HWND window, HDC dc, const RECT& bounds) {
    const auto dpi = GetDpiForWindow(window);
    constexpr UINT left = DT_LEFT | DT_VCENTER | DT_SINGLELINE;
    const auto label = [&](std::wstring_view text, int x, int y, int right, int bottom,
                           int size, bool bold, COLORREF color) {
        textAt(dc, text, box(dpi, x, y, right, bottom), scaled(size, dpi), bold, color, left);
    };
    const auto card = [&](int x, int y, int right, int bottom) {
        rounded(dc, box(dpi, x, y, right, bottom), scaled(22, dpi), paper, outline);
    };
    const auto field = [&](const FieldLayout& row) {
        const auto edit = GetDlgItem(window, row.id);
        const auto paintColor = IsWindowEnabled(edit) ? paper : surface;
        rounded(dc, box(dpi, row.x, row.y, row.x + row.width, row.y + 32), scaled(12, dpi),
                paintColor, GetFocus() == edit ? accent : outline);
    };

    fill(dc, bounds, surface);
    label(L"设置", 24, 18, 210, 52, 24, true, ink);
    if (app->restSettingsPage) {
        card(24, 67, 363, 407);
        card(376, 67, 596, 225);
        card(376, 237, 596, 345);
        card(376, 357, 596, 407);
        label(L"闭眼提醒与休息", 41, 79, 343, 106, 17, true, ink);
        label(L"桌面悬浮窗", 393, 79, 579, 106, 17, true, ink);
        label(L"休息文字大小", 393, 245, 579, 272, 17, true, ink);
        label(L"小", 455, 268, 471, 282, 10, false, quiet);
        label(L"大", 526, 268, 542, 282, 10, false, quiet);
        const auto sample = [&](int id, int y, int fallback) {
            const int size = MulDiv(13, restTextPercent(window, id, fallback), 100);
            textAt(dc, L"休息", box(dpi, 539, y, 585, y + 25), scaled(size, dpi), true, accentPressed);
        };
        sample(fullRestTextId, 282, app->settings.fullRestTextPercent);
        sample(partialRestTextId, 314, app->settings.partialRestTextPercent);
        label(L"设为 0 关闭跳过", 41, 181, 344, 200, 11, false, quiet);
        label(L"拖动预览的边缘调整大小", 41, 311, 344, 335, 12, false, quiet);

        fill(dc, box(dpi, 24, settingsFooter - 12, 596, settingsFooter - 11), outline);
        return;
    }
    card(24, 67, 363, 407);
    card(376, 67, 596, 314);
    card(376, 326, 596, 407);
    label(L"计时与提醒", 41, 79, 343, 108, 17, true, ink);
    label(L"外观", 393, 79, 579, 107, 17, true, ink);
    label(L"启动", 393, 335, 579, 364, 17, true, ink);
    label(L"背景", 393, 151, 480, 183, 13, false, ink);
    label(L"主窗口缩放", 393, 237, 483, 269, 13, false, ink);
    for (const auto& row : settingsRows) {
        if (row.id == forceRestId) label(L"0 立即休息", 41, 350, 225, 363, 11, false, quiet);
        if (row.id == 207) label(L"0 为关闭", 41, 208, 225, 221, 11, false, quiet);
        if (!row.unitId) {
            label(row.unit, row.x + row.width + 9, row.y, row.x + row.width + 48, row.y + 32, 12,
                  false, quiet);
        }
        field(row);
    }
    field(pathField);
    fill(dc, box(dpi, 24, settingsFooter - 12, 596, settingsFooter - 11), outline);
}

void enableImageControls(HWND window) {
    const bool enabled = SendDlgItemMessageW(window, imageModeId, CB_GETCURSEL, 0, 0) == 1;
    EnableWindow(GetDlgItem(window, imagePathId), enabled);
    EnableWindow(GetDlgItem(window, browseId), enabled);
    InvalidateRect(window, nullptr, FALSE);
}

void writeSettingsControls(HWND window) {
    const auto& stored = app->settings;
    const auto& t = stored.timing;
    for (const auto& [id, value] : numberFields(stored)) {
        SetDlgItemInt(window, id, static_cast<UINT>(*value), FALSE);
    }
    for (const auto& field : restDurationFields) {
        const bool inMinutes = stored.*field.inMinutes;
        const int seconds = t.*field.seconds;
        SetDlgItemInt(window, field.valueId, static_cast<UINT>(inMinutes ? seconds / focus::secondsInMinute : seconds), FALSE);
        SendDlgItemMessageW(window, field.unitId, CB_SETCURSEL, inMinutes ? 1 : 0, 0);
    }
    const auto zoom = std::ranges::find(focus::mainZoomLevels, stored.mainZoom);
    SendDlgItemMessageW(window, zoomId, CB_SETCURSEL, zoom - focus::mainZoomLevels.begin(), 0);
    SendDlgItemMessageW(window, imageModeId, CB_SETCURSEL, stored.imagePath.empty() ? 0 : 1, 0);
    SetDlgItemTextW(window, imagePathId, stored.imagePath.c_str());
    CheckDlgButton(window, startupId, startupEnabled() ? BST_CHECKED : BST_UNCHECKED);
    SendDlgItemMessageW(window, eyeModeId, CB_SETCURSEL, t.eyeMode == focus::EyeMode::earlyChoice ? 0 : 1, 0);
    SetDlgItemInt(window, eyeSkipsId, t.eyeSkipLimit, FALSE);
    SendDlgItemMessageW(window, restStyleId, CB_SETCURSEL, stored.partialRest ? 1 : 0, 0);
    SetDlgItemTextW(window, restTextId, stored.restText.c_str());
    SendDlgItemMessageW(window, fullRestTextId, TBM_SETPOS, TRUE, stored.fullRestTextPercent);
    SendDlgItemMessageW(window, partialRestTextId, TBM_SETPOS, TRUE, stored.partialRestTextPercent);
    CheckDlgButton(window, showEyeId, stored.showEyeCountdown ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(window, widgetEnabledId, stored.widgetEnabled ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(window, widgetRoundId, stored.widgetRound ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(window, widgetEyeId, stored.widgetEye ? BST_CHECKED : BST_UNCHECKED);
    enableImageControls(window);
}

void Application::openSettings() {
    if (settingsWindow) {
        SetForegroundWindow(settingsWindow);
        return;
    }
    RECT parent{};
    GetWindowRect(window, &parent);
    const UINT dpi = GetDpiForWindow(window);
    constexpr DWORD style = WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    constexpr DWORD exStyle = WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT;
    RECT bounds{0, 0, scaled(settingsWidth, dpi), scaled(settingsHeight, dpi)};
    AdjustWindowRectExForDpi(&bounds, style, FALSE, exStyle, dpi);
    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    settingsWindow = CreateWindowExW(exStyle, settingsClass, L"FocusInterval 设置", style,
        parent.left + ((parent.right - parent.left) - width) / 2,
        parent.top + ((parent.bottom - parent.top) - height) / 2, width, height, window, nullptr,
        instance, nullptr);
    if (settingsWindow) {
        writeSettingsControls(settingsWindow);
        EnableWindow(window, FALSE);
        ShowWindow(settingsWindow, SW_SHOW);
        SetFocus(GetDlgItem(settingsWindow, firstFieldId));
    }
}

void browseImage(HWND window) {
    std::wstring filename(32768, L'\0');
    OPENFILENAMEW choice{};
    choice.lStructSize = sizeof(choice);
    choice.hwndOwner = window;
    choice.lpstrFilter = L"图片\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.ico;*.webp;*.heic\0所有文件\0*.*\0";
    choice.lpstrFile = filename.data();
    choice.nMaxFile = static_cast<DWORD>(filename.size());
    choice.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
    if (GetOpenFileNameW(&choice)) SetDlgItemTextW(window, imagePathId, filename.c_str());
}

bool timingEqual(const focus::Timing& a, const focus::Timing& b) {
    return a.eyeMin == b.eyeMin && a.eyeMax == b.eyeMax && a.breakMinutes == b.breakMinutes &&
           a.idleMinutes == b.idleMinutes &&
           a.skipEyeMinutes == b.skipEyeMinutes;
}

void Application::acceptSettings(bool apply) {
    auto edited = settings;
    if (editedAlert) edited.alert = *editedAlert;
    if (editedRest) edited.rest = *editedRest;
    const auto selected = [&](int id) { return SendDlgItemMessageW(settingsWindow, id, CB_GETCURSEL, 0, 0); };
    const auto checked = [&](int id) { return IsDlgButtonChecked(settingsWindow, id) == BST_CHECKED; };
    edited.partialRest = selected(restStyleId) == 1;
    edited.restText = controlText(GetDlgItem(settingsWindow, restTextId));
    edited.showEyeCountdown = checked(showEyeId);
    edited.widgetEnabled = checked(widgetEnabledId);
    edited.fullRestTextPercent = restTextPercent(settingsWindow, fullRestTextId, edited.fullRestTextPercent);
    edited.partialRestTextPercent = restTextPercent(settingsWindow, partialRestTextId, edited.partialRestTextPercent);
    edited.widgetRound = checked(widgetRoundId);
    edited.widgetEye = checked(widgetEyeId);
    BOOL skipsTranslated = FALSE;
    const auto skips = GetDlgItemInt(settingsWindow, eyeSkipsId, &skipsTranslated, FALSE);
    const auto skipText = controlText(GetDlgItem(settingsWindow, eyeSkipsId));
    const bool validSkips = skipsTranslated && skips <= focus::maxEyeSkips &&
        std::ranges::all_of(skipText, [](wchar_t n) { return n >= L'0' && n <= L'9'; });
    if (!validSkips || (!edited.widgetRound && !edited.widgetEye)) {
        const auto message = !validSkips ? L"每轮跳过次数须为 0–99 的整数。" :
                             L"悬浮窗至少要显示一项倒计时。";
        selectSettingsPage(settingsWindow, true);
        MessageBoxW(settingsWindow, message, L"FocusInterval 设置", MB_OK | MB_ICONWARNING);
        SetFocus(GetDlgItem(settingsWindow, !validSkips ? eyeSkipsId : widgetRoundId));
        return;
    }
    edited.timing.eyeMode = selected(eyeModeId) == 1 ? focus::EyeMode::random : focus::EyeMode::earlyChoice;
    edited.timing.eyeSkipLimit = static_cast<int>(skips);
    const auto zoom = SendDlgItemMessageW(settingsWindow, zoomId, CB_GETCURSEL, 0, 0);
    if (zoom >= 0 && zoom < static_cast<LRESULT>(focus::mainZoomLevels.size())) {
        edited.mainZoom = focus::mainZoomLevels[static_cast<std::size_t>(zoom)];
    }
    auto& t = edited.timing;
    for (const auto& [id, field] : numberFields(edited)) {
        BOOL translated = FALSE;
        const auto value = GetDlgItemInt(settingsWindow, id, &translated, FALSE);
        if (!translated || value > 10000) {
            selectSettingsPage(settingsWindow, false);
            MessageBoxW(settingsWindow, L"请输入有效的整数。", L"FocusInterval 设置", MB_OK | MB_ICONWARNING);
            SetFocus(GetDlgItem(settingsWindow, id));
            return;
        }
        *field = static_cast<int>(value);
    }
    for (const auto& field : restDurationFields) {
        const bool inMinutes = SendDlgItemMessageW(settingsWindow, field.unitId, CB_GETCURSEL, 0, 0) == 1;
        const int factor = inMinutes ? focus::secondsInMinute : 1;
        const auto input = controlText(GetDlgItem(settingsWindow, field.valueId));
        BOOL translated = FALSE;
        const auto value = GetDlgItemInt(settingsWindow, field.valueId, &translated, FALSE);
        const bool digits = !input.empty() && std::ranges::all_of(input, [](wchar_t n) { return n >= L'0' && n <= L'9'; });
        if (!digits || !translated || value < static_cast<UINT>(field.minimum) ||
            value > static_cast<UINT>(focus::maxRestSeconds / factor)) {
            const auto message = field.minimum == 0 ? L"等待时间须为 0–3600 秒或 0–60 分钟。"
                                                    : L"休息时长须为 1–3600 秒或 1–60 分钟。";
            selectSettingsPage(settingsWindow, false);
            MessageBoxW(settingsWindow, message, L"FocusInterval 设置", MB_OK | MB_ICONWARNING);
            SetFocus(GetDlgItem(settingsWindow, field.valueId));
            return;
        }
        t.*field.seconds = static_cast<int>(value) * factor;
        edited.*field.inMinutes = inMinutes;
    }
    if (SendDlgItemMessageW(settingsWindow, imageModeId, CB_GETCURSEL, 0, 0) == 1) {
        edited.imagePath = controlText(GetDlgItem(settingsWindow, imagePathId));
        if (edited.imagePath.empty()) {
            MessageBoxW(settingsWindow, L"请选择本地图片，或输入图片 URL。", L"FocusInterval 设置",
                        MB_OK | MB_ICONWARNING);
            return;
        }
    } else {
        edited.imagePath.clear();
    }
    if (!focus::validSettings(edited)) {
        MessageBoxW(settingsWindow, L"闭眼间隔为 1–60 分钟，最长间隔须大于最短间隔。小休为 1–600 分钟，"
                    L"自动停止为 30–1440 分钟，不透明度为 10–95%。"
                    L"请检查闭眼避让的分钟数。", L"FocusInterval 设置", MB_OK | MB_ICONWARNING);
        return;
    }

    const bool newBackground = edited.imagePath != settings.imagePath;
    Image picture;
    if (newBackground && !picture.load(edited.imagePath)) {
        MessageBoxW(settingsWindow, L"无法读取该图片。请选择 Windows 支持的图片，或检查 URL 是否可用。",
                    L"FocusInterval 设置", MB_OK | MB_ICONWARNING);
        return;
    }
    const bool startup = IsDlgButtonChecked(settingsWindow, startupId) == BST_CHECKED;
    if (!updateStartupAndSettings(edited, startup)) return;

    const bool reset = apply || !timingEqual(settings.timing, edited.timing);
    const bool newZoom = settings.mainZoom != edited.mainZoom;
    const bool newRestLayout = settings.partialRest != edited.partialRest || editedRest.has_value();
    settings = std::move(edited);
    if (newRestLayout) closeRest();
    if (widgetWindow) repositionPopup(widgetWindow, widgetGesture);
    if (editedAlert && alertWindow) {
        SendMessageW(alertWindow, WM_CANCELMODE, 0, 0);
        moveAlert(alertWindow, alertBounds(settings.alert));
    }
    if (newZoom) {
        sizeMain();
        layoutMain();
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
    if (newBackground) {
        background = std::move(picture);
        backgroundLoaded = true;
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
    if (reset) {
        timer.reset(settings.timing, nowSeconds());
    } else {
        timer.setEyeMode(settings.timing.eyeMode, nowSeconds());
        timer.setEyeSkipLimit(settings.timing.eyeSkipLimit);
        timer.setForceRestSeconds(settings.timing.forceRestSeconds);
        timer.setRestDurations(settings.timing.eyeRestSeconds, settings.timing.shortRestSeconds);
    }
    for (auto overlay : restWindows) {
        layoutRest(overlay);
        InvalidateRect(overlay, nullptr, FALSE);
    }
    if (alertWindow) {
        layoutAlert(alertWindow, alertGesture);
        InvalidateRect(alertWindow, nullptr, FALSE);
    }
    DestroyWindow(settingsWindow);
    update();
}

RECT timerPanel(const RECT& bounds, UINT dpi) {
    const LONG gap = scaled(20, dpi);
    const LONG width = (std::min)(bounds.right - 2 * gap, LONG(scaled(600, dpi)));
    const LONG top = (std::max)(LONG(scaled(80, dpi)), (bounds.bottom - scaled(195, dpi)) / 2);
    return RECT{(bounds.right - width) / 2, top, (bounds.right + width) / 2, top + scaled(195, dpi)};
}

std::wstring eyeCountdown(Seconds now, bool compact = false) {
    if (app->timer.restKind() != Reminder::none) {
        return app->timer.restKind() == Reminder::eye ? L"闭眼休息中" : L"小休中";
    }
    if (app->timer.reminder() == Reminder::eye) return L"已提醒";
    if (app->timer.reminder() == Reminder::shortBreak) return L"小休待处理";
    auto text = timeText(app->timer.eyeRemaining(now));
    if (app->timer.canStartEyeEarly(now)) text += compact ? L" 可休息" : L" · 现在可休息";
    return text;
}

void drawTimerDisplay(HDC dc, RECT area, UINT dpi) {
    const bool overImage = !app->background.pixels.empty();
    const auto now = nowSeconds();
    const auto detail = overImage ? paper : quiet;
    const auto draw = [&](std::wstring_view text, int top, int bottom, int size, bool bold, COLORREF color) {
        const RECT bounds{area.left, area.top + scaled(top, dpi), area.right, area.top + scaled(bottom, dpi)};
        if (overImage) {
            auto shadow = bounds;
            OffsetRect(&shadow, 0, scaled(1, dpi));
            textAt(dc, text, shadow, scaled(size, dpi), bold, ink);
        }
        textAt(dc, text, bounds, scaled(size, dpi), bold, color);
    };
    draw(L"第 " + std::to_wstring(app->timer.roundNumber(now)) + L" 轮 · 倒计时", 16, 40, 16, false, detail);
    const bool showEye = app->settings.showEyeCountdown;
    draw(timeText(app->timer.remaining(now)), 42, showEye ? 126 : 138, showEye ? 57 : 62, true, overImage ? paper : ink);
    draw(L"总专注时间  " + timeText(app->timer.elapsed(now)), showEye ? 128 : 140,
         showEye ? 154 : 177, 17, false, detail);
    if (showEye) draw(L"下次闭眼提醒  " + eyeCountdown(now), 154, 183, 14, false, detail);
}

void paintTimer(HWND window, HDC dc, const RECT& bounds) {
    const auto dpi = app->mainDpi(window);
    app->background.paint(dc, bounds);
    const auto area = timerPanel(bounds, dpi);
    const LONG width = area.right - area.left;
    const LONG height = area.bottom - area.top;
    if (width <= 0 || height <= 0 || !RectVisible(dc, &area)) return;

    const auto saved = SaveDC(dc);
    if (saved && BeginPath(dc)) {
        RoundRect(dc, area.left, area.top, area.right, area.bottom, scaled(32, dpi), scaled(32, dpi));
        EndPath(dc);
        SelectClipPath(dc, RGN_AND);
    }

    const HDC panel = CreateCompatibleDC(dc);
    const auto bitmap = CreateCompatibleBitmap(dc, width, height);
    const auto cardColor = app->background.pixels.empty() ? paper : accentPressed;
    if (panel && bitmap) {
        const auto old = SelectObject(panel, bitmap);
        fill(panel, RECT{0, 0, width, height}, cardColor);
        const auto alpha = static_cast<BYTE>(app->settings.opacity * 255 / 100);
        AlphaBlend(dc, area.left, area.top, width, height, panel, 0, 0, width, height,
                   BLENDFUNCTION{AC_SRC_OVER, 0, alpha, 0});
        SelectObject(panel, old);
    } else {
        fill(dc, area, cardColor);
    }
    if (bitmap) DeleteObject(bitmap);
    if (panel) DeleteDC(panel);
    if (saved) RestoreDC(dc, saved);
    drawTimerDisplay(dc, area, dpi);
}

UINT alertDpi(HWND window) {
    RECT bounds{};
    GetClientRect(window, &bounds);
    return std::max(1, std::min({static_cast<int>(GetDpiForWindow(window)),
        MulDiv(bounds.right, 96, 290), MulDiv(bounds.bottom, 96, 144)}));
}

void layoutAlert(HWND window, const AlertGesture& gesture) {
    if (gesture.widget()) return;
    RECT bounds{};
    GetClientRect(window, &bounds);
    const bool restPreview = gesture.kind == PopupKind::restPreview;
    const auto dpi = restPreview ? restTextDpi(window, true, true) : alertDpi(window);
    const int width = scaled(134, dpi);
    const int top = (bounds.bottom - scaled(144, dpi)) / 2;
    const auto remaining = gesture.preview() ? std::nullopt : shownEyeSkips(app->shownReminder);
    const LONG buttonY = restPreview ? bounds.bottom - scaled(43, dpi)
                                    : top + scaled(remaining ? 90 : 94, dpi);
    const int buttonHeight = scaled(restPreview || remaining ? 35 : 39, dpi);
    const bool skip = remaining.value_or(0) > 0;
    const int gap = skip ? scaled(10, dpi) : 0;
    const auto primary = GetDlgItem(window, gesture.preview() ? previewDoneId : restId);
    const int x = (bounds.right - (skip ? width * 2 + gap : width)) / 2;
    MoveWindow(primary, x, buttonY, width, buttonHeight, TRUE);
    if (const auto button = GetDlgItem(window, skipRestId)) {
        if (skip) MoveWindow(button, x + width + gap, buttonY, width, buttonHeight, TRUE);
        ShowWindow(button, skip ? SW_SHOWNOACTIVATE : SW_HIDE);
    }
}

std::wstring widgetCaption(Seconds now) {
    std::wstring caption;
    if (app->settings.widgetRound) caption = L"本轮 " + timeText(app->timer.remaining(now));
    if (app->settings.widgetEye) {
        if (!caption.empty()) caption += L"  ·  ";
        caption += L"闭眼 " + eyeCountdown(now, true);
    }
    return caption;
}

focus::AlertPlacement widgetPlacement() {
    auto placement = app->settings.widget;
    auto sample = widgetCaption(nowSeconds());
    std::ranges::replace_if(sample, [](wchar_t c) { return c >= L'0' && c <= L'9'; }, L'0');
    if (sample != app->measuredWidgetText) {
        const auto dc = GetDC(nullptr);
        const auto font = createTextFont(widgetFontSize, true);
        SIZE text{};
        if (dc && font) {
            const auto old = SelectObject(dc, font);
            GetTextExtentPoint32W(dc, sample.data(), static_cast<int>(sample.size()), &text);
            SelectObject(dc, old);
        }
        if (font) DeleteObject(font);
        if (dc) ReleaseDC(nullptr, dc);
        app->widgetWidth = (text.cx > 0 ? text.cx : static_cast<int>(sample.size()) * widgetFontSize) + 18;
        app->measuredWidgetText = std::move(sample);
    }
    placement.width = app->widgetWidth;
    placement.height = 24;
    return placement;
}

void paintWidget(HWND window, HDC dc, const RECT& bounds) {
    const auto dpi = GetDpiForWindow(window);
    fill(dc, bounds, accentPressed);
    RECT textArea = bounds;
    InflateRect(&textArea, -scaled(6, dpi), 0);
    textAt(dc, widgetCaption(nowSeconds()), textArea, scaled(widgetFontSize, dpi), true, paper,
           DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

void Application::updateFloatingWindows(Seconds now) {
    if (settings.widgetEnabled && timer.state() != State::resting) {
        const auto placement = widgetPlacement();
        if (!widgetWindow) {
            widgetWindow = createAlert(widgetGesture, placement);
            shownWidgetWidth = placement.width;
            if (widgetWindow) ShowWindow(widgetWindow, SW_SHOWNOACTIVATE);
        }
        if (widgetWindow) {
            if (!widgetGesture.active && shownWidgetWidth != placement.width) {
                moveAlert(widgetWindow, popupBounds(PopupKind::widget, placement));
                shownWidgetWidth = placement.width;
            }
            InvalidateRect(widgetWindow, nullptr, FALSE);
        }
    } else if (widgetWindow) {
        DestroyWindow(widgetWindow);
    }

    if (timer.canStartEyeEarly(now)) {
        if (!earlyWindow) {
            focus::AlertPlacement button{earlyButtonWidth, earlyButtonHeight, settings.alert.monitor};
            const auto bounds = alertBounds(button);
            earlyWindow = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                earlyClass, L"FocusInterval 提前休息", WS_POPUP | WS_CLIPCHILDREN,
                bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
                nullptr, nullptr, instance, nullptr);
            if (earlyWindow) ShowWindow(earlyWindow, SW_SHOWNOACTIVATE);
        }
    } else if (earlyWindow) {
        DestroyWindow(earlyWindow);
    }
}

void paintAlert(HWND window, HDC dc, const RECT& bounds) {
    const UINT dpi = alertDpi(window);
    const auto& gesture = *reinterpret_cast<AlertGesture*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    const bool eye = app->shownReminder == Reminder::eye;
    const auto& colors = gesture.preview() ? breakAlert : alertColors(app->shownReminder);
    fill(dc, bounds, colors.background);
    const LONG top = (bounds.bottom - scaled(144, dpi)) / 2;
    const auto row = [&](int first, int last) {
        return RECT{0, top + scaled(first, dpi), bounds.right, top + scaled(last, dpi)};
    };
    const auto heading = gesture.preview() ? L"提醒弹窗预览" : eye ? L"闭眼提醒" : L"小休提醒";
    const auto instruction = gesture.preview() ? L"拖动卡片移动，拖动边缘调整大小。" :
        eye ? L"闭眼休息一下，放松眼睛。" : L"小休时间到了，离开屏幕活动一下。";
    textAt(dc, heading, row(3, 32), scaled(21, dpi), true, colors.text);
    textAt(dc, instruction, row(35, 58), scaled(15, dpi), false, colors.text);
    const bool minutes = app->shownGraceInMinutes;
    const auto seconds = app->timer.pendingGraceSeconds();
    const auto grace = std::to_wstring(minutes ? seconds / focus::secondsInMinute : seconds);
    const auto detail = gesture.preview() ? std::wstring(L"完成调整后，在设置页保存。") :
        grace + (minutes ? L" 分钟" : L" 秒") + L"内未处理将开始休息。";
    textAt(dc, detail, row(60, 82), scaled(14, dpi), false, colors.text);
    if (const auto count = gesture.preview() ? std::nullopt : shownEyeSkips(app->shownReminder)) {
        auto caption = row(127, 142);
        if (*count > 0) {
            RECT button{};
            GetWindowRect(GetDlgItem(window, skipRestId), &button);
            MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&button), 2);
            caption.left = button.left;
            caption.right = button.right;
        }
        drawEyeSkips(dc, caption, dpi, *count, colors.text);
    }
    if (gesture.preview()) {
        for (int i : {6, 10, 14}) {
            const int offset = scaled(i, dpi);
            const int edge = scaled(4, dpi);
            MoveToEx(dc, bounds.right - offset, bounds.bottom - edge, nullptr);
            LineTo(dc, bounds.right - edge, bounds.bottom - offset);
        }
    }
}

void paintPartialRest(HWND window, HDC dc, const RECT& bounds, bool preview) {
    const auto dpi = restTextDpi(window, true, preview);
    const LONG margin = scaled(12, dpi);
    const bool hasSkipLabel = !preview && shownEyeSkips(app->timer.restKind()).has_value();
    const LONG foot = bounds.bottom - scaled(hasSkipLabel ? 56 : 44, dpi);
    const auto row = [&](LONG a, LONG b) { return RECT{margin, a, bounds.right - margin, b}; };
    fill(dc, bounds, accentPressed);
    const bool eye = preview || app->timer.restKind() == Reminder::eye;
    const auto custom = preview ? controlText(GetDlgItem(app->settingsWindow, restTextId)) : app->settings.restText;
    const auto message = !custom.empty() ? custom : eye ? L"闭眼休息一下，放松眼睛。" : L"离开屏幕，活动一下身体。";
    textAt(dc, preview ? L"局部休息预览" : eye ? L"闭眼休息中" : L"小休中",
           row(scaled(8, dpi), scaled(33, dpi)), scaled(18, dpi), true, paper);
    textAt(dc, message, row(scaled(38, dpi), foot - scaled(35, dpi)), scaled(14, dpi), false, sage,
           DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
    textAt(dc, timeText(preview ? app->settings.timing.eyeRestSeconds : app->timer.restRemaining(nowSeconds())),
           row(foot - scaled(33, dpi), foot - scaled(4, dpi)), scaled(24, dpi), true, paper);
    if (preview) {
        SelectObject(dc, GetStockObject(DC_PEN));
        SetDCPenColor(dc, sage);
        for (int i : {6, 10, 14}) {
            const auto offset = scaled(i, dpi);
            const auto edge = scaled(4, dpi);
            MoveToEx(dc, bounds.right - offset, bounds.bottom - edge, nullptr);
            LineTo(dc, bounds.right - edge, bounds.bottom - offset);
        }
    }
}

RECT restSkipBounds(const RECT& bounds, UINT dpi, bool partial) {
    const LONG width = scaled(145, dpi);
    const LONG x = (bounds.right - width) / 2;
    const LONG top = partial ? bounds.bottom - scaled(53, dpi)
        : std::min(bounds.bottom - scaled(54, dpi), bounds.bottom / 2 + scaled(132, dpi));
    return RECT{x, top, x + width, top + scaled(partial ? 33 : 35, dpi)};
}

void layoutRest(HWND window) {
    const auto button = GetDlgItem(window, skipRestId);
    if (!button) return;
    const bool partial = app->partialRestWindow;
    const auto dpi = restTextDpi(window, partial);
    RECT bounds{};
    GetClientRect(window, &bounds);
    const auto buttonBounds = restSkipBounds(bounds, dpi, partial);
    MoveWindow(button, buttonBounds.left, buttonBounds.top, buttonBounds.right - buttonBounds.left,
               buttonBounds.bottom - buttonBounds.top, TRUE);
    ShowWindow(button, app->restCanSkip(nowSeconds()) ? SW_SHOWNOACTIVATE : SW_HIDE);
}

void paintRest(HWND window, HDC dc, const RECT& bounds);

void paintRestWindow(HWND window, HDC dc, const RECT& bounds) {
    const bool partial = app->partialRestWindow;
    if (partial) paintPartialRest(window, dc, bounds, false);
    else paintRest(window, dc, bounds);

    if (const auto count = shownEyeSkips(app->timer.restKind())) {
        const auto dpi = restTextDpi(window, partial);
        const auto button = restSkipBounds(bounds, dpi, partial);
        const auto top = button.bottom + scaled(2, dpi);
        drawEyeSkips(dc, RECT{button.left, top, button.right, top + scaled(14, dpi)}, dpi, *count, sage);
    }
}

void paintRest(HWND window, HDC dc, const RECT& bounds) {
    const auto dpi = restTextDpi(window, false);
    fill(dc, bounds, accentPressed);
    const LONG mid = bounds.bottom / 2;
    const auto row = [&](int a, int b) {
        return RECT{0, mid + scaled(a, dpi), bounds.right, mid + scaled(b, dpi)};
    };
    textAt(dc, L"休息中", row(-150, -79), scaled(49, dpi), true, paper);
    textAt(dc, L"请离开屏幕，活动一下身体，放松眼睛。", row(-63, -30), scaled(22, dpi), false,
           sage);
    textAt(dc, timeText(app->timer.restRemaining(nowSeconds())), row(-12, 78), scaled(64, dpi),
           true, paper);
    textAt(dc, L"倒计时结束后会自动回到计时器。", row(89, 120), scaled(17, dpi), false, sage);
}

using Painter = void (*)(HWND, HDC, const RECT&);

void paintWindow(HWND window, Painter painter) {
    PAINTSTRUCT paint{};
    const HDC screen = BeginPaint(window, &paint);
    RECT bounds{};
    GetClientRect(window, &bounds);
    const HDC memory = CreateCompatibleDC(screen);
    const int width = paint.rcPaint.right - paint.rcPaint.left;
    const int height = paint.rcPaint.bottom - paint.rcPaint.top;
    const auto bitmap = width > 0 && height > 0 ? CreateCompatibleBitmap(screen, width, height) : nullptr;
    if (memory && bitmap) {
        const auto old = SelectObject(memory, bitmap);
        SetViewportOrgEx(memory, -paint.rcPaint.left, -paint.rcPaint.top, nullptr);
        painter(window, memory, bounds);
        BitBlt(screen, paint.rcPaint.left, paint.rcPaint.top, width, height,
               memory, paint.rcPaint.left, paint.rcPaint.top, SRCCOPY);
        SelectObject(memory, old);
    } else {
        painter(window, screen, bounds);
    }
    if (bitmap) DeleteObject(bitmap);
    if (memory) DeleteDC(memory);
    EndPaint(window, &paint);
}

constexpr wchar_t trayOpenLabel[] = L"打开 FocusInterval";
constexpr wchar_t trayAboutLabel[] = L"关于 FocusInterval";
constexpr wchar_t trayExitLabel[] = L"退出";

void paintTrayMenuItem(HWND window, const DRAWITEMSTRUCT& item) {
    const auto dpi = GetDpiForWindow(window);
    RECT bounds = item.rcItem;
    fill(item.hDC, bounds, paper);
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    InflateRect(&bounds, -scaled(3, dpi), -scaled(2, dpi));
    if (selected) rounded(item.hDC, bounds, scaled(12, dpi), sage, sage);
    bounds.left += scaled(12, dpi);
    const bool opening = item.itemID == showId;
    textAt(item.hDC, opening ? trayOpenLabel : item.itemID == aboutId ? trayAboutLabel : trayExitLabel, bounds, scaled(14, dpi),
           opening, ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

void trayMenu(HWND window, POINT point) {
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    const auto brush = CreateSolidBrush(paper);
    MENUINFO colors{sizeof(colors)};
    colors.fMask = MIM_BACKGROUND;
    colors.hbrBack = brush;
    if (brush) SetMenuInfo(menu, &colors);
    const auto insert = [menu](UINT position, UINT id, const wchar_t* label) {
        MENUITEMINFOW item{sizeof(item)};
        item.fMask = MIIM_FTYPE | MIIM_ID | MIIM_STRING;
        item.fType = MFT_OWNERDRAW;
        item.wID = id;
        item.dwTypeData = const_cast<wchar_t*>(label);
        InsertMenuItemW(menu, position, TRUE, &item);
    };
    insert(0, showId, trayOpenLabel);
    insert(1, aboutId, trayAboutLabel);
    insert(2, exitId, trayExitLabel);
    SetMenuDefaultItem(menu, showId, FALSE);
    SetForegroundWindow(window);
    const UINT command = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD,
        point.x, point.y, 0, window, nullptr);
    DestroyMenu(menu);
    if (brush) DeleteObject(brush);
    PostMessageW(window, WM_NULL, 0, 0);
    if (command) PostMessageW(window, WM_COMMAND, command, 0);
}


LRESULT CALLBACK mainProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == app->taskbarCreated) {
        app->addTray();
        if (!app->trayActive && !IsWindowVisible(window)) app->show();
        return 0;
    }
    switch (message) {
    case WM_CREATE:
        roundedButton(window, L"开始", toggleId, 0, 0, 105, 40);
        roundedButton(window, L"重置", resetId, 0, 0, 105, 40);
        roundedButton(window, L"设置", settingsId, 0, 0, 105, 40);
        return 0;
    case WM_GETMINMAXINFO: {
        auto& sizes = *reinterpret_cast<MINMAXINFO*>(lp);
        const auto dpi = app->preferredMainDpi(window);
        sizes.ptMinTrackSize = POINT{scaled(445, dpi), scaled(370, dpi)};
        return 0;
    }
    case WM_SIZE:
        if (app->window) {
            if (wp != SIZE_MINIMIZED) app->layoutMain();
            app->schedule(nowSeconds());
        }
        return 0;
    case WM_SHOWWINDOW:
        if (app->window) app->schedule(nowSeconds());
        return 0;
    case WM_DPICHANGED: {
        auto target = *reinterpret_cast<const RECT*>(lp);
        if (!IsZoomed(window) && !IsIconic(window)) {
            const auto monitor = MonitorFromRect(&target, MONITOR_DEFAULTTONEAREST);
            const auto work = monitorInfo(monitor).rcWork;
            const LONG width = std::min(target.right - target.left, work.right - work.left);
            const LONG height = std::min(target.bottom - target.top, work.bottom - work.top);
            target.left = std::clamp(target.left, work.left, work.right - width);
            target.top = std::clamp(target.top, work.top, work.bottom - height);
            target.right = target.left + width;
            target.bottom = target.top + height;
        }
        SetWindowPos(window, nullptr, target.left, target.top, target.right - target.left,
                     target.bottom - target.top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_DISPLAYCHANGE:
        if (!app->restWindows.empty()) {
            app->closeRest();
            app->showRest();
        }
        [[fallthrough]];
    case WM_SETTINGCHANGE:
        if (message == WM_DISPLAYCHANGE || wp == SPI_SETWORKAREA) {
            repositionPopup(app->alertWindow, app->alertGesture);
            repositionPopup(app->previewWindow, app->previewGesture);
            repositionPopup(app->restPreviewWindow, app->restPreviewGesture);
            repositionPopup(app->widgetWindow, app->widgetGesture);
            if (app->partialRestWindow && !app->restWindows.empty()) {
                moveAlert(app->restWindows.front(), popupBounds(PopupKind::restPreview, app->settings.rest));
            }
            if (app->earlyWindow) DestroyWindow(app->earlyWindow);
            app->update();
        }
        break;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) app->update();
        return TRUE;
    case WM_ERASEBKGND:
        return 1;
    case WM_MEASUREITEM: {
        auto& item = *reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
        if (item.CtlType != ODT_MENU) break;
        const auto dpi = GetDpiForWindow(window);
        item.itemWidth = scaled(160, dpi);
        item.itemHeight = scaled(36, dpi);
        return TRUE;
    }
    case WM_MENUCHAR: {
        const auto key = towlower(LOWORD(wp));
        if (key == L'o') return MAKELRESULT(0, MNC_EXECUTE);
        if (key == L'a') return MAKELRESULT(1, MNC_EXECUTE);
        if (key == L'x') return MAKELRESULT(2, MNC_EXECUTE);
        break;
    }
    case WM_DRAWITEM:
        if (const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp); item.CtlType == ODT_MENU) {
            paintTrayMenuItem(window, item);
            return TRUE;
        }
        return paintButton(window, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    case WM_PAINT:
        paintWindow(window, paintTimer);
        return 0;
    case WM_TIMER:
        if (wp == wakeTimer) app->update();
        return 0;
    case autoStoppedMessage:
        if (IsWindowVisible(window) && !IsIconic(window) && IsWindowEnabled(window)) {
            MessageBoxW(window, L"由于长时间没有用户交互，计时器已自动停止。", L"FocusInterval",
                        MB_OK | MB_ICONINFORMATION);
        } else {
            app->notify(L"自动停止", L"由于长时间没有用户交互，计时器已自动停止。");
        }
        return 0;
    case showMessage:
        app->show();
        app->update();
        return 0;
    case trayMessage: {
        app->timer.activity(nowSeconds());
        const auto event = LOWORD(lp);
        if (event == WM_CONTEXTMENU || (!app->trayVersion4 && event == WM_RBUTTONUP)) {
            POINT point{GET_X_LPARAM(wp), GET_Y_LPARAM(wp)};
            if (app->trayVersion4 || GetCursorPos(&point)) trayMenu(window, point);
        }
        if (event == NIN_SELECT || event == NIN_KEYSELECT ||
            (!app->trayVersion4 && (event == WM_LBUTTONUP || event == WM_LBUTTONDBLCLK))) {
            app->show();
            app->update();
        }
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case toggleId: {
            const auto now = nowSeconds();
            app->timer.toggle(now);
            app->update();
            break;
        }
        case resetId:
            if (MessageBoxW(window, L"重置倒计时和累计专注时间？", L"FocusInterval",
                            MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
                app->timer.reset(app->settings.timing, nowSeconds());
                app->update();
            }
            break;
        case settingsId:
            app->openSettings();
            break;
        case aboutId:
            app->openAbout();
            break;
        case exitId:
            DestroyWindow(window);
            break;
        case showId:
            app->show();
            app->update();
            break;
        }
        return 0;
    case WM_CLOSE:
        if (app->trayActive) {
            ShowWindow(window, SW_HIDE);
            app->schedule(nowSeconds());
        } else {
            DestroyWindow(window);
        }
        return 0;
    case WM_DESTROY:
        KillTimer(window, wakeTimer);
        app->closeAlert();
        app->closeRest();
        if (app->widgetWindow) DestroyWindow(app->widgetWindow);
        if (app->earlyWindow) DestroyWindow(app->earlyWindow);
        if (app->trayActive) {
            auto data = app->trayData(0);
            Shell_NotifyIconW(NIM_DELETE, &data);
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

LRESULT CALLBACK settingsProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_CREATE: {
        SetWindowLongPtrW(window, GWLP_USERDATA, static_cast<LONG_PTR>(GetDpiForWindow(window)));
        const auto dpi = GetDpiForWindow(window);
        for (const auto& row : settingsRows) {
            const int labelX = row.x < 300 ? 41 : 393;
            control(window, L"STATIC", row.label, SS_NOPREFIX | SS_CENTERIMAGE, 0,
                    labelX, row.y, row.x - labelX - 8, row.id == 207 || row.id == forceRestId ? 20 : 32);
            const auto edit = settingsEdit(window, row, ES_NUMBER);
            SendMessageW(edit, EM_SETLIMITTEXT, 4, 0);
            if (row.unitId) {
                const auto unit = control(window, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST,
                                          row.unitId, row.x + row.width + 6, row.y + 2, 54, 100);
                SendMessageW(unit, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"秒"));
                SendMessageW(unit, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"分钟"));
            }
        }
        const auto mode = control(window, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST,
                                  imageModeId, 490, 153, 88, 123);
        SendMessageW(mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"护眼绿"));
        SendMessageW(mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"图片"));
        const auto path = settingsEdit(window, pathField, 0);
        SendMessageW(path, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"图片路径或 URL"));
        roundedButton(window, L"浏览…", browseId, 519, 200, 59, 32);
        control(window, L"BUTTON", L"开机自启", WS_TABSTOP | BS_AUTOCHECKBOX,
                startupId, 393, 370, 185, 24);
        const auto zoom = control(window, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST,
                                  zoomId, 490, 240, 88, 216);
        for (const int level : focus::mainZoomLevels) {
            const auto label = std::to_wstring(level) + L"%";
            SendMessageW(zoom, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        }
        roundedButton(window, L"调整提醒弹窗", previewAlertId, 393, 275, 108, 29);
        roundedButton(window, L"恢复默认", resetAlertId, 507, 275, 71, 29);
        for (auto child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
            SetPropW(child, settingsPageKey, reinterpret_cast<HANDLE>(1));
        }
        createRestSettingsControls(window);
        for (auto child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
            if (!GetPropW(child, settingsPageKey)) SetPropW(child, settingsPageKey, reinterpret_cast<HANDLE>(2));
        }
        roundedButton(window, L"基本设置", basePageId, 367, 19, 92, 33);
        roundedButton(window, L"休息和悬浮窗", restPageId, 468, 19, 128, 33);
        roundedButton(window, L"关于", aboutId, 24, settingsFooter, 78, 34);
        roundedButton(window, L"取消", IDCANCEL, 305, settingsFooter, 77, 34);
        roundedButton(window, L"应用并重置", applyId, 390, settingsFooter, 108, 34);
        roundedButton(window, L"保存", saveId, 506, settingsFooter, 90, 34);
        updateSettingsFont(window, dpi);
        selectSettingsPage(window, false);
        return 0;
    }
    case DM_GETDEFID:
        return MAKELRESULT(saveId, DC_HASDEFID);
    case WM_DRAWITEM:
        return paintButton(window, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paintWindow(window, paintSettings);
        return 0;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        const auto dc = reinterpret_cast<HDC>(wp);
        const auto child = reinterpret_cast<HWND>(lp);
        const auto color = IsWindowEnabled(child) ? paper : surface;
        SetTextColor(dc, ink);
        SetBkColor(dc, color);
        SetDCBrushColor(dc, color);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    case WM_CTLCOLORBTN:
        SetBkColor(reinterpret_cast<HDC>(wp), paper);
        SetTextColor(reinterpret_cast<HDC>(wp), ink);
        SetDCBrushColor(reinterpret_cast<HDC>(wp), paper);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    case WM_DPICHANGED: {
        const auto oldDpi = static_cast<int>(GetWindowLongPtrW(window, GWLP_USERDATA));
        const auto dpi = static_cast<int>(LOWORD(wp));
        const auto& target = *reinterpret_cast<const RECT*>(lp);
        SetWindowPos(window, nullptr, target.left, target.top, target.right - target.left,
                     target.bottom - target.top, SWP_NOZORDER | SWP_NOACTIVATE);
        if (oldDpi > 0 && dpi != oldDpi) {
            for (HWND child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
                RECT bounds{};
                GetWindowRect(child, &bounds);
                MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&bounds), 2);
                MoveWindow(child, MulDiv(bounds.left, dpi, oldDpi), MulDiv(bounds.top, dpi, oldDpi),
                    MulDiv(bounds.right - bounds.left, dpi, oldDpi),
                    MulDiv(bounds.bottom - bounds.top, dpi, oldDpi), TRUE);
            }
            SetWindowLongPtrW(window, GWLP_USERDATA, dpi);
            updateSettingsFont(window, static_cast<UINT>(dpi));
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    }
    case WM_HSCROLL: {
        const int id = lp ? GetDlgCtrlID(reinterpret_cast<HWND>(lp)) : 0;
        if (id == fullRestTextId || id == partialRestTextId) {
            const int y = id == fullRestTextId ? 282 : 314;
            const auto sampleBounds = box(GetDpiForWindow(window), 539, y, 585, y + 25);
            InvalidateRect(window, &sampleBounds, FALSE);
            if (id == partialRestTextId && app->restPreviewWindow) {
                layoutAlert(app->restPreviewWindow, app->restPreviewGesture);
                InvalidateRect(app->restPreviewWindow, nullptr, FALSE);
            }
        }
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == restTextId && HIWORD(wp) == EN_CHANGE && app->restPreviewWindow) {
            InvalidateRect(app->restPreviewWindow, nullptr, FALSE);
        }
        if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) {
            const auto edit = reinterpret_cast<HWND>(lp);
            RECT bounds{};
            GetWindowRect(edit, &bounds);
            MapWindowPoints(HWND_DESKTOP, window, reinterpret_cast<POINT*>(&bounds), 2);
            const auto dpi = GetDpiForWindow(window);
            InflateRect(&bounds, scaled(10, dpi), scaled(7, dpi));
            InvalidateRect(window, &bounds, FALSE);
            return 0;
        }
        switch (LOWORD(wp)) {
        case imageModeId:
            if (HIWORD(wp) == CBN_SELCHANGE) enableImageControls(window);
            break;
        case basePageId:
        case restPageId:
            selectSettingsPage(window, LOWORD(wp) == restPageId);
            break;
        case restPreviewId:
            app->showRestPreview();
            break;
        case previewAlertId:
            app->showAlertPreview();
            break;
        case resetAlertId:
            app->editedAlert = focus::AlertPlacement{};
            if (app->previewWindow) DestroyWindow(app->previewWindow);
            break;
        case aboutId:
            app->openAbout();
            break;
        case browseId:
            browseImage(window);
            break;
        case IDOK:
        case saveId:
            app->acceptSettings(false);
            break;
        case applyId:
            app->acceptSettings(true);
            break;
        case IDCANCEL:
            DestroyWindow(window);
            break;
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        if (const auto font = RemovePropW(window, settingsFontKey)) DeleteObject(font);
        if (app->previewWindow) DestroyWindow(app->previewWindow);
        if (app->restPreviewWindow) DestroyWindow(app->restPreviewWindow);
        app->editedAlert.reset();
        app->editedRest.reset();
        app->settingsWindow = nullptr;
        if (IsWindow(app->window)) {
            EnableWindow(app->window, TRUE);
            if (IsWindowVisible(app->window)) SetForegroundWindow(app->window);
        }
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

enum AlertEdge { leftEdge = 1, topEdge = 2, rightEdge = 4, bottomEdge = 8 };

focus::AlertPlacement currentPlacement(const AlertGesture& gesture) {
    if (gesture.widget()) return widgetPlacement();
    if (gesture.kind == PopupKind::restPreview) return app->editedRest ? *app->editedRest : app->settings.rest;
    if (gesture.preview() && app->editedAlert) return *app->editedAlert;
    return app->settings.alert;
}

void repositionPopup(HWND window, const AlertGesture& gesture) {
    if (!window) return;
    SendMessageW(window, WM_CANCELMODE, 0, 0);
    moveAlert(window, popupBounds(gesture.kind, currentPlacement(gesture)));
}

int resizeEdges(HWND window, POINT point) {
    RECT bounds{};
    GetWindowRect(window, &bounds);
    const int grip = scaled(9, GetDpiForWindow(window));
    const int horizontal = point.x < bounds.left + grip ? leftEdge :
                           point.x >= bounds.right - grip ? rightEdge : 0;
    const int vertical = point.y < bounds.top + grip ? topEdge :
                         point.y >= bounds.bottom - grip ? bottomEdge : 0;
    return horizontal | vertical;
}

void startAlertGesture(HWND window, AlertGesture& gesture, POINT point, bool button) {
    if (gesture.active) return;
    gesture.placement = currentPlacement(gesture);
    gesture.origin = point;
    gesture.onButton = button;
    gesture.moved = false;
    gesture.edges = gesture.preview() && !button ? resizeEdges(window, point) : 0;
    GetWindowRect(window, &gesture.bounds);
    // A reminder opens without activation. A mouse press activates it so capture can follow the pointer across screens.
    SetForegroundWindow(window);
    SetCapture(window);
    gesture.active = GetCapture() == window;
    if (gesture.active && button) {
        SendDlgItemMessageW(window, gesture.preview() ? previewDoneId : restId, BM_SETSTATE, TRUE, 0);
    }
}

void dragAlert(HWND window, AlertGesture& gesture, POINT point) {
    const int dx = point.x - gesture.origin.x;
    const int dy = point.y - gesture.origin.y;
    if (!gesture.moved && !gesture.edges) {
        const auto dpi = GetDpiForWindow(window);
        if (std::abs(dx) < GetSystemMetricsForDpi(SM_CXDRAG, dpi) &&
            std::abs(dy) < GetSystemMetricsForDpi(SM_CYDRAG, dpi)) return;
    }
    if (!gesture.moved && dx == 0 && dy == 0) return;
    if (!gesture.moved && gesture.onButton) {
        SendDlgItemMessageW(window, gesture.preview() ? previewDoneId : restId, BM_SETSTATE, FALSE, 0);
    }
    gesture.moved = true;

    RECT bounds = gesture.bounds;
    if (gesture.edges) {
        const auto monitor = MonitorFromRect(&gesture.bounds, MONITOR_DEFAULTTONEAREST);
        const auto work = monitorInfo(monitor).rcWork;
        const auto dpi = monitorDpi(monitor);
        const LONG minimumWidth = std::min<LONG>(scaled(focus::minAlertWidth, dpi), bounds.right - bounds.left);
        const LONG minimumHeight = std::min<LONG>(scaled(focus::minAlertHeight, dpi), bounds.bottom - bounds.top);
        if (gesture.edges & leftEdge) bounds.left = std::clamp(bounds.left + dx, work.left, bounds.right - minimumWidth);
        if (gesture.edges & rightEdge) bounds.right = std::clamp(bounds.right + dx, bounds.left + minimumWidth, work.right);
        if (gesture.edges & topEdge) bounds.top = std::clamp(bounds.top + dy, work.top, bounds.bottom - minimumHeight);
        if (gesture.edges & bottomEdge) bounds.bottom = std::clamp(bounds.bottom + dy, bounds.top + minimumHeight, work.bottom);
    } else {
        const auto monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
        const auto work = monitorInfo(monitor).rcWork;
        const auto size = alertSize(gesture.placement, monitorDpi(monitor), work);
        const LONG x = point.x - MulDiv(gesture.origin.x - bounds.left, size.cx, bounds.right - bounds.left);
        const LONG y = point.y - MulDiv(gesture.origin.y - bounds.top, size.cy, bounds.bottom - bounds.top);
        bounds.left = std::clamp(x, work.left, work.right - size.cx);
        bounds.top = std::clamp(y, work.top, work.bottom - size.cy);
        bounds.right = bounds.left + size.cx;
        bounds.bottom = bounds.top + size.cy;
    }
    moveAlert(window, bounds);
}

void rememberAlert(HWND window, const AlertGesture& gesture) {
    auto placement = gesture.placement;
    RECT bounds{};
    GetWindowRect(window, &bounds);
    const auto monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    const auto info = monitorInfo(monitor);
    const auto dpi = monitorDpi(monitor);
    const auto& work = info.rcWork;
    const LONG width = bounds.right - bounds.left;
    const LONG height = bounds.bottom - bounds.top;
    if (gesture.edges & (leftEdge | rightEdge)) {
        placement.width = std::clamp(MulDiv(width, 96, dpi), focus::minAlertWidth, focus::maxAlertDimension);
    }
    if (gesture.edges & (topEdge | bottomEdge)) {
        placement.height = std::clamp(MulDiv(height, 96, dpi), focus::minAlertHeight, focus::maxAlertDimension);
    }
    placement.monitor = monitorIdentity(info);
    const auto relative = [](LONG offset, LONG travel) {
        return travel > 0 ? std::clamp(MulDiv(offset, focus::alertPositionScale, travel), 0, focus::alertPositionScale) :
                            focus::alertPositionScale;
    };
    placement.x = relative(bounds.left - work.left, work.right - work.left - width);
    placement.y = relative(bounds.top - work.top, work.bottom - work.top - height);
    if (gesture.kind == PopupKind::restPreview) {
        app->editedRest = std::move(placement);
    } else if (gesture.preview()) {
        app->editedAlert = std::move(placement);
    } else {
        if (gesture.widget()) {
            app->settings.widget.monitor = std::move(placement.monitor);
            app->settings.widget.x = placement.x;
            app->settings.widget.y = placement.y;
        } else {
            app->settings.alert = std::move(placement);
        }
        try {
            focus::saveSettings(app->settings);
        } catch (...) {
            app->notify(L"保存失败", L"窗口位置仅在本次运行中有效。");
        }
    }
}

LRESULT CALLBACK alertButtonInput(HWND button, UINT message, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR reference) {
    auto& gesture = *reinterpret_cast<AlertGesture*>(reference);
    const auto popup = GetParent(button);
    if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
        POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ClientToScreen(button, &point);
        startAlertGesture(popup, gesture, point, true);
        return 0;
    }
    if (message == WM_LBUTTONUP && gesture.active && GetCapture() == popup) {
        POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        MapWindowPoints(button, popup, &point, 1);
        return SendMessageW(popup, message, wp, MAKELPARAM(point.x, point.y));
    }
    return DefSubclassProc(button, message, wp, lp);
}

LRESULT CALLBACK alertProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCCREATE) {
        const auto create = reinterpret_cast<const CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    const auto gesturePtr = reinterpret_cast<AlertGesture*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!gesturePtr) return DefWindowProcW(window, message, wp, lp);
    auto& gesture = *gesturePtr;
    const auto mousePoint = [window, lp] {
        POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ClientToScreen(window, &point);
        return point;
    };
    switch (message) {
    case WM_CREATE: {
        gesture.active = false;
        if (gesture.widget()) return 0;
        const auto button = roundedButton(window, gesture.preview() ? L"完成调整" : L"开始休息",
                                          gesture.preview() ? previewDoneId : restId, 0, 0, 134, 39);
        if (button) {
            SetWindowSubclass(button, alertButtonInput, 1, reinterpret_cast<DWORD_PTR>(&gesture));
        }
        if (!gesture.preview()) roundedButton(window, L"跳过此次休息", skipRestId, 0, 0, 134, 39);
        layoutAlert(window, gesture);
        return 0;
    }
    case WM_SIZE:
    case WM_DPICHANGED:
        layoutAlert(window, gesture);
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case DM_GETDEFID:
        if (gesture.preview()) return MAKELRESULT(previewDoneId, DC_HASDEFID);
        break;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        startAlertGesture(window, gesture, mousePoint(), false);
        return 0;
    case WM_MOUSEMOVE:
        if (gesture.active) dragAlert(window, gesture, mousePoint());
        return 0;
    case WM_LBUTTONUP:
        if (gesture.active) {
            dragAlert(window, gesture, mousePoint());
            gesture.active = false;
            ReleaseCapture();
            const int button = gesture.preview() ? previewDoneId : restId;
            SendDlgItemMessageW(window, button, BM_SETSTATE, FALSE, 0);
            if (gesture.moved) rememberAlert(window, gesture);
            else if (!gesture.widget() && (!gesture.preview() || gesture.onButton)) {
                SendMessageW(window, WM_COMMAND, button, 0);
            }
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (gesture.active) {
            gesture.active = false;
            SendDlgItemMessageW(window, gesture.preview() ? previewDoneId : restId, BM_SETSTATE, FALSE, 0);
            if (gesture.moved) moveAlert(window, popupBounds(gesture.kind, currentPlacement(gesture)));
        }
        return 0;
    case WM_CANCELMODE:
        if (gesture.active && GetCapture() == window) ReleaseCapture();
        return 0;
    case WM_SETCURSOR:
        if (gesture.preview() && LOWORD(lp) == HTCLIENT) {
            POINT point{};
            GetCursorPos(&point);
            const int edges = resizeEdges(window, point);
            if (edges) {
                const auto cursor = edges == (leftEdge | topEdge) || edges == (rightEdge | bottomEdge) ? IDC_SIZENWSE :
                                    edges == (leftEdge | bottomEdge) || edges == (rightEdge | topEdge) ? IDC_SIZENESW :
                                    edges & (leftEdge | rightEdge) ? IDC_SIZEWE : IDC_SIZENS;
                SetCursor(LoadCursorW(nullptr, cursor));
                return TRUE;
            }
        }
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_DRAWITEM:
        return paintButton(window, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    case WM_PAINT:
        if (gesture.widget()) {
            paintWindow(window, paintWidget);
        } else if (gesture.kind == PopupKind::restPreview) {
            paintWindow(window, [](HWND w, HDC dc, const RECT& bounds) { paintPartialRest(w, dc, bounds, true); });
        } else {
            paintWindow(window, paintAlert);
        }
        return 0;
    case WM_COMMAND:
        if (gesture.preview() && (LOWORD(wp) == previewDoneId || LOWORD(wp) == IDCANCEL)) {
            DestroyWindow(window);
            if (app->settingsWindow) SetForegroundWindow(app->settingsWindow);
        } else if (gesture.kind == PopupKind::reminder && LOWORD(wp) == restId) {
            app->beginAlertRest(window);
        } else if (gesture.kind == PopupKind::reminder && LOWORD(wp) == skipRestId) {
            app->skipEyeFrom(window);
        }
        return 0;
    case WM_CLOSE:
        if (gesture.preview()) DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        gesture.active = false;
        if (GetCapture() == window) ReleaseCapture();
        switch (gesture.kind) {
        case PopupKind::reminder: app->alertWindow = nullptr; break;
        case PopupKind::reminderPreview: app->previewWindow = nullptr; break;
        case PopupKind::restPreview: app->restPreviewWindow = nullptr; break;
        case PopupKind::widget: app->widgetWindow = nullptr; break;
        }
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

LRESULT CALLBACK restProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_CREATE:
        roundedButton(window, L"跳过此次休息", skipRestId, 0, 0, 145, 35);
        layoutRest(window);
        return 0;
    case WM_SIZE:
        layoutRest(window);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_DRAWITEM:
        return paintButton(window, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    case WM_PAINT:
        paintWindow(window, paintRestWindow);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == skipRestId) app->skipEyeFrom(window);
        return 0;
    case WM_MOUSEACTIVATE:
        if (app->partialRestWindow) return MA_NOACTIVATE;
        break;
    case WM_CHAR:
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_CONTEXTMENU:
    case WM_CLOSE:
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

void paintEarlyButton(HWND window, const DRAWITEMSTRUCT& item) {
    const auto dpi = GetDpiForWindow(window);
    const auto& bounds = item.rcItem;
    const auto height = bounds.bottom - bounds.top;
    const auto px = [dpi](int value) { return scaled(value, dpi); };
    DWORD_PTR hovered = 0;
    GetWindowSubclass(item.hwndItem, buttonAppearance, 1, &hovered);
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const auto color = pressed ? sage : hovered ? surface : paper;
    rounded(item.hDC, bounds, height, color, pressed ? accent : outline);

    const LONG x = bounds.left + px(23);
    const LONG y = (bounds.top + bounds.bottom) / 2;
    const LONG radius = px(13);
    rounded(item.hDC, RECT{x - radius, y - radius, x + radius, y + radius}, radius * 2,
            pressed ? paper : sage, pressed ? paper : sage);
    const auto pen = CreatePen(PS_SOLID, px(1), accentPressed);
    if (pen) {
        const auto old = SelectObject(item.hDC, pen);
        const POINT lid[] = {{x - px(7), y - px(2)}, {x - px(3), y + px(4)},
                             {x + px(3), y + px(4)}, {x + px(7), y - px(2)}};
        const POINT lashes[] = {{x - px(4), y + px(1)}, {x, y + px(2)}, {x + px(4), y + px(1)}};
        PolyBezier(item.hDC, lid, static_cast<DWORD>(std::size(lid)));
        for (int i = 0; i < 3; ++i) {
            MoveToEx(item.hDC, lashes[i].x, lashes[i].y, nullptr);
            LineTo(item.hDC, lashes[i].x + px(i - 1), lashes[i].y + px(3));
        }
        SelectObject(item.hDC, old);
        DeleteObject(pen);
    }
    auto label = bounds;
    label.left += px(45);
    label.right -= px(11);
    textAt(item.hDC, controlText(item.hwndItem), label, px(14), true, accentPressed);
}

LRESULT CALLBACK earlyProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_CREATE:
        roundedButton(window, L"闭眼休息", earlyRestId, 0, 0, earlyButtonWidth, earlyButtonHeight, 0);
        return 0;
    case WM_SIZE: {
        const int width = LOWORD(lp);
        const int height = HIWORD(lp);
        if (width > 0 && height > 0) {
            const auto region = CreateRoundRectRgn(0, 0, width, height, height, height);
            if (region && !SetWindowRgn(window, region, TRUE)) DeleteObject(region);
        }
        MoveWindow(GetDlgItem(window, earlyRestId), 0, 0, width, height, TRUE);
        return 0;
    }
    case WM_DPICHANGED:
        moveAlert(window, *reinterpret_cast<const RECT*>(lp));
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_DRAWITEM:
        paintEarlyButton(window, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == earlyRestId && app->earlyWindow == window) {
            app->timer.startEyeEarly(nowSeconds());
            app->update();
        }
        return 0;
    case WM_CLOSE:
        return 0;
    case WM_DESTROY:
        app->earlyWindow = nullptr;
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

bool registerWindows(HINSTANCE instance) {
    const auto loadIcon = [instance](int width, int height) {
        return static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_FOCUSINTERVAL), IMAGE_ICON,
                                             width, height, LR_SHARED));
    };
    const auto bigIcon = loadIcon(GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON));
    const auto smallIcon = loadIcon(GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON));
    if (!bigIcon || !smallIcon) return false;
    const std::pair<const wchar_t*, WNDPROC> classes[] = {
        {mainClass, mainProc}, {settingsClass, settingsProc}, {alertClass, alertProc}, {restClass, restProc}, {earlyClass, earlyProc}};
    for (const auto& [name, procedure] : classes) {
        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = procedure;
        windowClass.hInstance = instance;
        windowClass.hIcon = bigIcon;
        windowClass.hIconSm = smallIcon;
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (name == settingsClass) {
            windowClass.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
        }
        windowClass.lpszClassName = name;
        if (!RegisterClassExW(&windowClass)) return false;
    }
    return true;
}

int run(HINSTANCE instance, bool startup) {
    Application application(instance);
    app = &application;
    if (!registerWindows(instance)) return 1;
    const UINT dpi = GetDpiForSystem();
    application.window = CreateWindowExW(0, mainClass, L"FocusInterval",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, scaled(760, dpi),
        scaled(520, dpi), nullptr, nullptr, instance, nullptr);
    if (!application.window) return 1;
    if (app->settings.mainZoom != 100) app->sizeMain();
    app->layoutMain();
    const bool tray = app->addTray();
    if (startup) app->timer.toggle(nowSeconds());
    if (!startup || !tray) app->show();
    app->update();

    MSG message{};
    BOOL retrieved;
    while ((retrieved = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (app->timer.state() == State::running &&
            ((message.message >= WM_MOUSEFIRST && message.message <= WM_MOUSELAST) ||
             (message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST))) {
            app->timer.activity(nowSeconds());
        }
        const auto dialog = app->settingsWindow;
        const auto root = GetAncestor(message.hwnd, GA_ROOT);
        if ((root == app->previewWindow || root == app->restPreviewWindow) && root &&
            IsDialogMessageW(root, &message)) continue;
        if (dialog && IsDialogMessageW(dialog, &message)) continue;
        if (message.message == WM_KEYDOWN && message.wParam == VK_TAB && IsWindowEnabled(app->window) &&
            IsWindowVisible(app->window) && GetAncestor(message.hwnd, GA_ROOT) == app->window) {
            auto child = GetFocus();
            if (!IsChild(app->window, child)) child = nullptr;
            const auto next = GetNextDlgTabItem(app->window, child, GetKeyState(VK_SHIFT) < 0);
            if (next) SetFocus(next);
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return retrieved < 0 ? 1 : static_cast<int>(message.wParam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    const INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_WIN95_CLASSES | ICC_BAR_CLASSES};
    InitCommonControlsEx(&controls);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    const bool startup = args && count == 2 && std::wstring_view(args[1]) == L"--startup";
    if (args) LocalFree(args);

    const HANDLE mutex = CreateMutexW(nullptr, FALSE, instanceMutex);
    const DWORD mutexError = GetLastError();
    if (!mutex) {
        MessageBoxW(nullptr, L"无法检查 FocusInterval 的运行状态。", L"FocusInterval", MB_OK | MB_ICONERROR);
        return 1;
    }
    if (mutexError == ERROR_ALREADY_EXISTS) {
        if (!startup) {
            for (int attempt = 0; attempt < 40; ++attempt) {
                if (auto previous = FindWindowW(mainClass, nullptr)) {
                    DWORD owner = 0;
                    GetWindowThreadProcessId(previous, &owner);
                    AllowSetForegroundWindow(owner);
                    PostMessageW(previous, showMessage, 0, 0);
                    break;
                }
                Sleep(50);
            }
        }
        CloseHandle(mutex);
        return 0;
    }

    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int result = 1;
    if (SUCCEEDED(com)) {
        try {
            result = run(instance, startup);
        } catch (...) {
            MessageBoxW(nullptr, L"应用程序无法启动或继续运行。", L"FocusInterval", MB_OK | MB_ICONERROR);
        }
        CoUninitialize();
    }
    CloseHandle(mutex);
    return result;
}
