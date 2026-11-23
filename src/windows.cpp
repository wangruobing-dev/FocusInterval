#include "resource.h"
#include "settings.h"
#include "timer.h"

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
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

void textAt(HDC dc, std::wstring_view value, RECT bounds, int size, bool bold, COLORREF color,
            UINT alignment = DT_CENTER | DT_VCENTER | DT_SINGLELINE) {
    HFONT font = CreateFontW(-size, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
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

struct Application {
    HINSTANCE instance;
    HWND window = nullptr;
    HWND settingsWindow = nullptr;
    HWND alertWindow = nullptr;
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
    void showRest();
    void update();
    void openSettings();
    void acceptSettings(bool apply);

    void layoutMain() const {
        RECT bounds{};
        GetClientRect(window, &bounds);
        const auto dpi = GetDpiForWindow(window);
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
        if ((IsWindowVisible(window) && !IsIconic(window) && timer.state() == State::running) ||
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

bool paintButton(HWND parent, const DRAWITEMSTRUCT& item) {
    if (item.CtlType != ODT_BUTTON || (GetWindowLongPtrW(item.hwndItem, GWL_STYLE) & BS_TYPEMASK) != BS_OWNERDRAW) {
        return false;
    }
    const auto dpi = GetDpiForWindow(parent);
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool down = (item.itemState & ODS_SELECTED) != 0;
    DWORD_PTR hovered = 0;
    GetWindowSubclass(item.hwndItem, buttonAppearance, 1, &hovered);
    const bool primary = item.CtlID == toggleId || item.CtlID == saveId || item.CtlID == restId;
    const bool onMain = parent == app->window;
    const auto* reminderColors = item.CtlID == restId ? &alertColors(app->shownReminder) : nullptr;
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
        const auto under = reminderColors ? reminderColors->background : item.CtlID == browseId ? paper : surface;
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

void Application::showAlert(Reminder kind) {
    closeAlert();
    const auto monitor = MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    if (GetMonitorInfoW(monitor, &info)) {
        const UINT dpi = GetDpiForWindow(window);
        const int width = scaled(320, dpi);
        const int height = scaled(165, dpi);
        const int gap = scaled(12, dpi);
        alertWindow = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            alertClass, L"FocusInterval 提醒", WS_POPUP | WS_BORDER, info.rcWork.right - width - gap,
            info.rcWork.bottom - height - gap, width, height, nullptr, nullptr, instance, nullptr);
        if (alertWindow) {
            ShowWindow(alertWindow, SW_SHOWNOACTIVATE);
            return;
        }
    }

    if (kind == Reminder::eye) {
        notify(L"闭眼提醒", L"该闭眼休息一下了。");
    } else {
        notify(L"小休提醒", L"小休时间到了。");
    }
}

BOOL CALLBACK createRestWindow(HMONITOR monitor, HDC, LPRECT, LPARAM param) {
    auto& application = *reinterpret_cast<Application*>(param);
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return TRUE;
    const auto& bounds = info.rcMonitor;
    const auto overlay = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        restClass, L"FocusInterval 休息中", WS_POPUP, bounds.left, bounds.top,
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

void Application::update() {
    auto now = nowSeconds();
    timer.advance(now);
    const State current = timer.state();
    const Reminder pending = timer.reminder();
    if (pending != shownReminder) {
        shownReminder = pending;
        if (pending == Reminder::none) closeAlert();
        else showAlert(pending);
    }
    if (current == State::resting) {
        showRest();
        for (auto overlay : restWindows) {
            RECT updateRect{};
            GetClientRect(overlay, &updateRect);
            const LONG center = updateRect.bottom / 2;
            const auto dpi = GetDpiForWindow(overlay);
            updateRect.top = center - scaled(12, dpi);
            updateRect.bottom = center + scaled(78, dpi);
            InvalidateRect(overlay, &updateRect, FALSE);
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
        const auto panel = timerPanel(bounds, GetDpiForWindow(window));
        InvalidateRect(window, &panel, FALSE);
    }
    if (timer.takeAutoStopped()) {
        PostMessageW(window, autoStoppedMessage, 0, 0);
    }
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
    FieldLayout{forceRestId, 244, 330, 60, L"未处理提醒后自动开始休息", L"分钟"},
    FieldLayout{205, 244, 364, 60, L"无操作自动停止", L"分钟"},
    FieldLayout{206, 490, 110, 64, L"不透明度", L"%"},
};
constexpr FieldLayout pathField{imagePathId, 393, 200, 119, L"", L""};

struct RestDurationField {
    int valueId;
    int unitId;
    int focus::Timing::*seconds;
    bool Settings::*inMinutes;
};

constexpr std::array restDurationFields{
    RestDurationField{eyeRestId, eyeRestUnitId, &focus::Timing::eyeRestSeconds, &Settings::eyeRestInMinutes},
    RestDurationField{shortRestId, shortRestUnitId, &focus::Timing::shortRestSeconds, &Settings::shortRestInMinutes},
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
    if (previous) DeleteObject(previous);
}

HWND settingsEdit(HWND window, const FieldLayout& row, DWORD style) {
    return control(window, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | style,
                   row.id, row.x + 9, row.y + 6, row.width - 18, 20);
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
    label(L"设置", 24, 18, 595, 52, 24, true, ink);
    card(24, 67, 363, 407);
    card(376, 67, 596, 244);
    card(376, 256, 596, 345);
    label(L"计时与提醒", 41, 79, 343, 108, 17, true, ink);
    label(L"外观", 393, 79, 579, 107, 17, true, ink);
    label(L"启动", 393, 266, 579, 295, 17, true, ink);
    label(L"背景", 393, 151, 480, 183, 13, false, ink);
    for (const auto& row : settingsRows) {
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
    SetDlgItemInt(window, forceRestId, static_cast<UINT>(t.forceRestMinutes), FALSE);
    SendDlgItemMessageW(window, imageModeId, CB_SETCURSEL, stored.imagePath.empty() ? 0 : 1, 0);
    SetDlgItemTextW(window, imagePathId, stored.imagePath.c_str());
    CheckDlgButton(window, startupId, startupEnabled() ? BST_CHECKED : BST_UNCHECKED);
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
    auto& t = edited.timing;
    for (const auto& [id, field] : numberFields(edited)) {
        BOOL translated = FALSE;
        const auto value = GetDlgItemInt(settingsWindow, id, &translated, FALSE);
        if (!translated || value > 10000) {
            MessageBoxW(settingsWindow, L"请输入有效的整数。", L"FocusInterval 设置", MB_OK | MB_ICONWARNING);
            SetFocus(GetDlgItem(settingsWindow, id));
            return;
        }
        *field = static_cast<int>(value);
    }
    for (const auto& field : restDurationFields) {
        const bool inMinutes = SendDlgItemMessageW(settingsWindow, field.unitId, CB_GETCURSEL, 0, 0) == 1;
        const int factor = inMinutes ? focus::secondsInMinute : 1;
        BOOL translated = FALSE;
        const auto value = GetDlgItemInt(settingsWindow, field.valueId, &translated, FALSE);
        if (!translated || value == 0 || value > static_cast<UINT>(focus::maxRestSeconds / factor)) {
            MessageBoxW(settingsWindow, L"休息时长须为 1–3600 秒或 1–60 分钟。", L"FocusInterval 设置",
                        MB_OK | MB_ICONWARNING);
            SetFocus(GetDlgItem(settingsWindow, field.valueId));
            return;
        }
        t.*field.seconds = static_cast<int>(value) * factor;
        edited.*field.inMinutes = inMinutes;
    }
    BOOL translated = FALSE;
    const auto grace = GetDlgItemInt(settingsWindow, forceRestId, &translated, FALSE);
    if (!translated || grace < focus::minForceRestMinutes || grace > focus::maxForceRestMinutes) {
        MessageBoxW(settingsWindow, L"自动开始休息的等待时间须为 1–60 分钟。", L"FocusInterval 设置",
                    MB_OK | MB_ICONWARNING);
        SetFocus(GetDlgItem(settingsWindow, forceRestId));
        return;
    }
    t.forceRestMinutes = static_cast<int>(grace);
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
    settings = std::move(edited);
    if (newBackground) {
        background = std::move(picture);
        backgroundLoaded = true;
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
    if (reset) {
        timer.reset(settings.timing, nowSeconds());
    } else {
        timer.setForceRestMinutes(settings.timing.forceRestMinutes);
        timer.setRestDurations(settings.timing.eyeRestSeconds, settings.timing.shortRestSeconds);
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
    draw(timeText(app->timer.remaining(now)), 42, 138, 62, true, overImage ? paper : ink);
    draw(L"总专注时间  " + timeText(app->timer.elapsed(now)), 140, 177, 17, false, detail);
}

void paintTimer(HWND window, HDC dc, const RECT& bounds) {
    const auto dpi = GetDpiForWindow(window);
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

void paintAlert(HWND window, HDC dc, const RECT& bounds) {
    const UINT dpi = GetDpiForWindow(window);
    const bool eye = app->shownReminder == Reminder::eye;
    const auto& colors = alertColors(app->shownReminder);
    fill(dc, bounds, colors.background);
    textAt(dc, eye ? L"闭眼提醒" : L"小休提醒", RECT{0, scaled(12, dpi), bounds.right,
           scaled(41, dpi)}, scaled(21, dpi), true, colors.text);
    textAt(dc, eye ? L"闭眼休息一下，放松眼睛。" : L"小休时间到了，离开屏幕活动一下。",
           RECT{0, scaled(46, dpi), bounds.right, scaled(67, dpi)}, scaled(15, dpi),
           false, colors.text);
    const auto grace = std::to_wstring(app->timer.pendingGraceMinutes());
    textAt(dc, grace + L" 分钟内未处理将开始强制休息。", RECT{0, scaled(69, dpi), bounds.right,
           scaled(90, dpi)}, scaled(14, dpi), false, colors.text);
}

void paintRest(HWND window, HDC dc, const RECT& bounds) {
    const UINT dpi = GetDpiForWindow(window);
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
    textAt(item.hDC, opening ? trayOpenLabel : trayExitLabel, bounds, scaled(14, dpi),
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
    insert(1, exitId, trayExitLabel);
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
        const auto dpi = GetDpiForWindow(window);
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
        const auto& target = *reinterpret_cast<const RECT*>(lp);
        SetWindowPos(window, nullptr, target.left, target.top, target.right - target.left,
                     target.bottom - target.top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_DISPLAYCHANGE:
        if (!app->restWindows.empty()) {
            app->closeRest();
            app->showRest();
        }
        return 0;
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
        if (key == L'o' || key == L'x') return MAKELRESULT(key == L'o' ? 0 : 1, MNC_EXECUTE);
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
        case restId:
            app->timer.startRest(nowSeconds());
            app->update();
            break;
        case settingsId:
            app->openSettings();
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
                    labelX, row.y, row.x - labelX - 8, row.id == 207 ? 20 : 32);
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
                startupId, 393, 303, 185, 24);
        roundedButton(window, L"取消", IDCANCEL, 305, settingsFooter, 77, 34);
        roundedButton(window, L"应用并重置", applyId, 390, settingsFooter, 108, 34);
        roundedButton(window, L"保存", saveId, 506, settingsFooter, 90, 34);
        updateSettingsFont(window, dpi);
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
    case WM_COMMAND:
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
        app->settingsWindow = nullptr;
        if (IsWindow(app->window)) {
            EnableWindow(app->window, TRUE);
            if (IsWindowVisible(app->window)) SetForegroundWindow(app->window);
        }
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

LRESULT CALLBACK alertProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_CREATE:
        roundedButton(window, L"开始休息", restId, 92, 103, 134, 39, 0);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_DRAWITEM:
        return paintButton(window, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    case WM_PAINT:
        paintWindow(window, paintAlert);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == restId) PostMessageW(app->window, WM_COMMAND, restId, 0);
        return 0;
    case WM_CLOSE:
        return 0;
    case WM_DESTROY:
        app->alertWindow = nullptr;
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

LRESULT CALLBACK restProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paintWindow(window, paintRest);
        return 0;
    case WM_CHAR:
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_CONTEXTMENU:
    case WM_CLOSE:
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
        {mainClass, mainProc}, {settingsClass, settingsProc}, {alertClass, alertProc}, {restClass, restProc}};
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
    InitCommonControls();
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
