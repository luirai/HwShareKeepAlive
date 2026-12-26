#include "common.h"
#include <shellapi.h>
#include <wtsapi32.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "wtsapi32.lib")

namespace {
constexpr wchar_t title[] = L"华为分享保活";
constexpr wchar_t prefs[] = L"Software\\HwShareKeepAlive";
constexpr wchar_t trayClass[] = L"HwShareKeepAlive.Tray";
constexpr wchar_t logClass[] = L"HwShareKeepAlive.Log";
constexpr UINT trayEvent = WM_APP + 4;
enum Command : UINT { Once = 1, Pause, Startup, History, Exit };

HWND tray, history, lines;
NOTIFYICONDATAW icon{};
UINT taskbarCreated;
bool paused, stopping, registered, sessionWatch, menuOpen, version4;
const wchar_t* status = L"读取状态中";

bool ReadPause() {
    DWORD value = 0, size = sizeof(value);
    LSTATUS result = RegGetValueW(HKEY_CURRENT_USER, prefs, L"Paused",
        RRF_RT_REG_DWORD, nullptr, &value, &size);
    if (result == ERROR_SUCCESS) return value == 1;
    if (result == ERROR_FILE_NOT_FOUND) return false;
    Log(L"偏好读取失败，已暂停 %ld", result);
    return true;
}

void TogglePause() {
    paused = !paused;
    Configure(paused, false);
    DWORD value = paused ? 1 : 0;
    LSTATUS result = RegSetKeyValueW(HKEY_CURRENT_USER, prefs, L"Paused", REG_DWORD, &value, sizeof(value));
    if (result == ERROR_SUCCESS) return;
    Log(L"偏好保存失败 %ld", result);
    NOTIFYICONDATAW warning = icon;
    warning.uFlags = NIF_INFO;
    warning.dwInfoFlags = NIIF_WARNING;
    StringCchCopyW(warning.szInfoTitle, ARRAYSIZE(warning.szInfoTitle), title);
    StringCchCopyW(warning.szInfo, ARRAYSIZE(warning.szInfo), L"本次设置生效，重启后可能恢复原值。");
    Shell_NotifyIconW(NIM_MODIFY, &warning);
}

// Recheck at click time. Never replace a different command, data type or malformed string.
UINT StartupFlags(bool toggle) {
    constexpr wchar_t name[] = L"HwShareKeepAlive";
    constexpr wchar_t run[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    wchar_t exe[MAX_PATH], expected[MAX_PATH + 2], value[MAX_PATH + 2];
    DWORD length = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    if (!length || length >= ARRAYSIZE(exe)) return MF_GRAYED;
    StringCchPrintfW(expected, ARRAYSIZE(expected), L"\"%s\"", exe);
    HKEY key;
    REGSAM access = KEY_QUERY_VALUE | (toggle ? KEY_SET_VALUE : 0);
    LSTATUS error = RegOpenKeyExW(HKEY_CURRENT_USER, run, 0, access, &key);
    if (error != ERROR_SUCCESS) {
        if (toggle) Log(L"自启读写失败 %ld", error);
        return MF_GRAYED;
    }
    DWORD type = 0, size = sizeof(value);
    DWORD bytes = (length + 3) * sizeof(wchar_t);
    error = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(value), &size);
    bool own = error == ERROR_SUCCESS && type == REG_SZ && size == bytes &&
        value[length + 2] == 0 && CompareStringOrdinal(value, -1, expected, -1, TRUE) == CSTR_EQUAL;
    bool editable = own || error == ERROR_FILE_NOT_FOUND;
    if (toggle && editable) {
        error = own ? RegDeleteValueW(key, name) :
            RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(expected), bytes);
        if (error != ERROR_SUCCESS) Log(L"自启读写失败 %ld", error);
        else own = !own;
    }
    RegCloseKey(key);
    return editable ? (own ? MF_CHECKED : MF_UNCHECKED) : MF_GRAYED;
}

void UpdateIcon() {
    wchar_t tip[ARRAYSIZE(icon.szTip)];
    StringCchPrintfW(tip, ARRAYSIZE(tip), L"%s · %s%s", title, status, LogFailed() ? L"（日志不可写）" : L"");
    if (registered && lstrcmpW(icon.szTip, tip) == 0) return;
    StringCchCopyW(icon.szTip, ARRAYSIZE(icon.szTip), tip);
    if (registered && Shell_NotifyIconW(NIM_MODIFY, &icon)) return;
    registered = Shell_NotifyIconW(NIM_ADD, &icon) != FALSE;
    if (!registered) {
        SetTimer(tray, 1, 2500, nullptr);
        return;
    }
    KillTimer(tray, 1);
    icon.uVersion = NOTIFYICON_VERSION_4;
    version4 = Shell_NotifyIconW(NIM_SETVERSION, &icon) != FALSE;
    Log(L"托盘就绪");
}

void RenderLog() {
    if (!history || !lines) return;
    wchar_t snapshot[32 * 256 + 1];
    LogSnapshot(snapshot, ARRAYSIZE(snapshot));
    SetWindowTextW(history, LogFailed() ?
        L"华为分享保活 · 最近 32 条运行记录（日志不可写，仅内存）" :
        L"华为分享保活 · 最近 32 条运行记录（keepalive.log）");
    SetWindowTextW(lines, snapshot);
    SendMessageW(lines, EM_SETSEL, static_cast<WPARAM>(-1), -1);
    SendMessageW(lines, WM_VSCROLL, SB_BOTTOM, 0);
}

LRESULT CALLBACK LogProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        lines = CreateWindowExW(0, L"EDIT", nullptr, WS_CHILD | WS_VISIBLE | WS_VSCROLL |
            WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOHSCROLL | ES_AUTOVSCROLL,
            0, 0, 0, 0, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!lines) return -1;
        SendMessageW(lines, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), FALSE);
        return 0;
    case WM_SIZE:
        MoveWindow(lines, 0, 0, LOWORD(lp), HIWORD(lp), TRUE);
        return 0;
    case WM_DESTROY:
        history = lines = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void ShowHistory() {
    if (!history) {
        history = CreateWindowExW(0, logClass, title, WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, 780, 450, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!history) { Log(L"无法显示运行记录 %lu", GetLastError()); return; }
        RenderLog();
    }
    ShowWindow(history, IsIconic(history) ? SW_RESTORE : SW_SHOW);
    // The installer may supply SW_HIDE for the process's first ShowWindow.
    if (!IsWindowVisible(history)) ShowWindow(history, SW_SHOW);
}

void RequestExit() {
    if (stopping) return;
    stopping = true;
    if (menuOpen) EndMenu();
    status = L"正在退出，等待本次分享窗口安全关闭";
    UpdateIcon();
    StopMonitor();
}

void ShowMenu(POINT pt) {
    if (menuOpen) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    if (!stopping) Refresh();
    UINT flags = stopping ? MF_GRAYED : MF_ENABLED;
    AppendMenuW(menu, MF_GRAYED, 0, icon.szTip);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, flags, Once, L"立即开启一次");
    AppendMenuW(menu, flags, Pause, paused ? L"恢复自动保活" : L"暂停自动保活");
    AppendMenuW(menu, flags | StartupFlags(false), Startup, L"开机自启");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, flags, History, L"运行记录");
    AppendMenuW(menu, flags, Exit, L"退出");
    menuOpen = true;
    // Only for the user's explicit tray menu. The monitor never activates a window.
    SetForegroundWindow(tray);
    UINT choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
        pt.x, pt.y, 0, tray, nullptr);
    PostMessageW(tray, WM_NULL, 0, 0);
    menuOpen = false;
    DestroyMenu(menu);
    if (stopping) return;
    switch (choice) {
    case Once: Configure(paused, true); break;
    case Pause: TogglePause(); break;
    case Startup: StartupFlags(true); break;
    case History: ShowHistory(); break;
    case Exit: RequestExit(); break;
    }
}

LRESULT CALLBACK TrayProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (taskbarCreated && msg == taskbarCreated) {
        registered = false;
        UpdateIcon();
        return 0;
    }
    switch (msg) {
    case trayEvent:
        if (!version4 && lp == WM_RBUTTONUP) {
            POINT point{};
            if (GetCursorPos(&point)) ShowMenu(point);
        } else if (version4 && (LOWORD(lp) == WM_CONTEXTMENU || LOWORD(lp) == NIN_KEYSELECT)) {
            POINT point{static_cast<short>(LOWORD(wp)), static_cast<short>(HIWORD(wp))};
            if (point.x == -1 && point.y == -1) GetCursorPos(&point);
            ShowMenu(point);
        }
        return 0;
    case WM_TIMER: UpdateIcon(); return 0;
    case WM_STATUS:
        if (!stopping) { status = CurrentStatus(); UpdateIcon(); }
        return 0;
    case WM_LOG: UpdateIcon(); RenderLog(); return 0;
    case WM_WTSSESSION_CHANGE: Interrupt(); return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMSUSPEND || wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND)
            Interrupt();
        return TRUE;
    case WM_CLOSE: RequestExit(); return 0;
    case WM_STOPPED:
        if (stopping) DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (sessionWatch) WTSUnRegisterSessionNotification(hwnd);
        if (history) DestroyWindow(history);
        if (registered) Shell_NotifyIconW(NIM_DELETE, &icon);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int Run(HINSTANCE module) {
    WNDCLASSW wc{};
    wc.hInstance = module;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(module, MAKEINTRESOURCEW(101));
    if (!wc.hIcon) return 1;
    wc.lpszClassName = logClass;
    wc.lpfnWndProc = LogProc;
    if (!RegisterClassW(&wc)) return 1;
    wc.lpszClassName = trayClass;
    wc.lpfnWndProc = TrayProc;
    if (!RegisterClassW(&wc)) return 1;
    tray = CreateWindowExW(WS_EX_TOOLWINDOW, trayClass, title, WS_POPUP, 0, 0, 0, 0,
                           nullptr, nullptr, module, nullptr);
    if (!tray) return 1;
    InitLog(tray);
    Log(L"准备启动 v1.0.1 pid=%lu", GetCurrentProcessId());
    paused = ReadPause();
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    icon.cbSize = sizeof(icon);
    icon.hWnd = tray;
    icon.uID = 1;
    icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    icon.uCallbackMessage = trayEvent;
    icon.hIcon = wc.hIcon;
    UpdateIcon();
    if (!StartMonitor(tray, paused)) {
        Log(L"监控启动失败");
        DestroyWindow(tray);
        return 1;
    }
    sessionWatch = WTSRegisterSessionNotification(tray, NOTIFY_FOR_THIS_SESSION) != FALSE;
    if (!sessionWatch) Log(L"会话通知不可用 %lu", GetLastError());
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (!stopping) StopMonitor();
    JoinMonitor();
    Log(L"退出");
    return 0;
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\HwShareKeepAlive");
    if (!mutex) return 1;
    int result = GetLastError() == ERROR_ALREADY_EXISTS ? 0 : Run(instance);
    CloseHandle(mutex);
    return result;
}
