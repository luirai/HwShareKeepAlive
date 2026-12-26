#include "common.h"
#include <process.h>
#include <shlobj.h>
#include <tlhelp32.h>
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

namespace {
bool DefaultInput() {
    HDESK input = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!input) return false;
    wchar_t name[64];
    DWORD size;
    bool ok = GetUserObjectInformationW(input, UOI_NAME, name, sizeof name, &size)
           && lstrcmpiW(name, L"Default") == 0;
    CloseDesktop(input);
    return ok;
}

// A failed or incomplete enumeration must not authorize a second sender.
bool SenderFree() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof entry;
    BOOL found = Process32FirstW(snapshot, &entry);
    while (found && lstrcmpiW(entry.szExeFile, L"HwShareUI.exe") != 0)
        found = Process32NextW(snapshot, &entry);
    bool free = !found && GetLastError() == ERROR_NO_MORE_FILES;
    CloseHandle(snapshot);
    return free;
}

struct Page {
    DWORD pid;
    HWND window;
    unsigned count;

    bool owns(HWND hwnd) const {
        DWORD actual;
        wchar_t name[64];
        return GetWindowThreadProcessId(hwnd, &actual) && actual == pid
            && GetClassNameW(hwnd, name, ARRAYSIZE(name))
            && lstrcmpW(name, L"RightSendMainPage") == 0;
    }
    static BOOL CALLBACK Find(HWND hwnd, LPARAM data) {
        auto& page = *reinterpret_cast<Page*>(data);
        if (page.owns(hwnd)) {
            ++page.count;
            page.window = hwnd;
        }
        return TRUE;
    }
};

bool RequestClose(HDESK desk, const PROCESS_INFORMATION& child) {
    Page page{ child.dwProcessId, nullptr, 0 };
    if (!EnumDesktopWindows(desk, Page::Find, reinterpret_cast<LPARAM>(&page))) return false;
    const State latest = ReadState();
    return CanClose(latest, WaitForSingleObject(child.hProcess, 0) == WAIT_TIMEOUT, page.count == 1)
        && page.owns(page.window) && IsWindowEnabled(page.window)
        && PostMessageW(page.window, WM_CLOSE, 0, 0);
}

// Even on pause or exit, finish only the page launched by this attempt.
Result Finish(HDESK desk, const PROCESS_INFORMATION& child, ULONGLONG start) {
    DWORD delay = 50;
    bool enabled = false, pending = false;
    for (;;) {
        DWORD wait = WaitForSingleObject(child.hProcess, delay);
        if (wait == WAIT_FAILED) {
            Log(L"等待分享窗口失败 %lu", GetLastError());
            return Result::Failed;
        }
        ULONGLONG elapsed = GetTickCount64() - start;
        if (wait == WAIT_OBJECT_0) {
            Log(L"本次分享窗口已退出 elapsedMs=%llu", elapsed);
            return Result::Attempted;
        }
        if (!pending && elapsed >= 6500) {
            pending = true;
            Display(L"等待本次分享窗口安全退出");
        }
        if (!enabled && ReadState().enabled()) {
            enabled = true;
            Log(L"首次读到开启 launchMs=%llu", elapsed);
            delay = 1600; // Wait on the process itself throughout the grace period.
            continue;
        }
        if (!enabled && elapsed < 5000) continue;
        if (RequestClose(desk, child)) delay = pending ? 15000 : 2500;
        else delay = pending ? 1000 : 250;
    }
}

struct Attempt {
    State expected;
    LONG version;
    ULONGLONG deadline;
    wchar_t directory[MAX_PATH];
    wchar_t file[MAX_PATH];
    wchar_t name[80];
    HDESK desk;
    Result result;

    Result run() {
        // No DESKTOP_SWITCHDESKTOP right. Only this short-lived thread attaches.
        desk = CreateDesktopW(name, nullptr, nullptr, 0, 0xC7, nullptr);
        if (!desk || !SetThreadDesktop(desk)) {
            Log(L"创建或连接临时桌面失败 %lu", GetLastError());
            return Result::Failed;
        }
        wchar_t desktop[96], command[MAX_PATH + 8];
        StringCchPrintfW(desktop, ARRAYSIZE(desktop), L"WinSta0\\%ls", name);
        StringCchPrintfW(command, ARRAYSIZE(command), L"\"%ls\" 0", file);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        si.lpDesktop = desktop;
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION child{};
        bool available = DefaultInput() && SenderFree();
        State latest = ReadState();
        if (!CanStart(expected, latest, Cancelled(version, deadline), available)) {
            Display(L"状态变化，取消重开");
            return Result::Deferred;
        }
        ULONGLONG start = GetTickCount64();
        if (!CreateProcessW(file, command, nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                            nullptr, directory, &si, &child)) {
            Log(L"启动华为分享失败 %lu", GetLastError());
            return Result::Failed;
        }
        CloseHandle(child.hThread);
        Log(L"独立桌面已启动华为分享 pid=%lu", child.dwProcessId);
        Result outcome = Finish(desk, child, start);
        CloseHandle(child.hProcess);
        return outcome;
    }

    static unsigned __stdcall Start(void* data) {
        auto& attempt = *static_cast<Attempt*>(data);
        attempt.result = attempt.run();
        return 0;
    }
};
} // namespace

Result Launch(State expected, LONG version, ULONGLONG deadline) {
    if (!DefaultInput()) {
        Display(L"等待解锁");
        return Result::Deferred;
    }
    if (!SenderFree()) {
        Display(L"等待华为分享窗口退出");
        return Result::Deferred;
    }
    Attempt attempt{};
    attempt.expected = expected;
    attempt.version = version;
    attempt.deadline = deadline;
    attempt.result = Result::Failed;
    GUID id;
    wchar_t guid[40];
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, guid, ARRAYSIZE(guid))
        || FAILED(SHGetFolderPathW(nullptr, CSIDL_PROGRAM_FILES, nullptr, SHGFP_TYPE_CURRENT, attempt.directory))
        || FAILED(StringCchCatW(attempt.directory, MAX_PATH, L"\\Huawei\\PCManager"))
        || FAILED(StringCchPrintfW(attempt.file, MAX_PATH, L"%ls\\HwShareUI.exe", attempt.directory))) {
        Log(L"生成桌面名称或定位电脑管家目录失败");
        return Result::Failed;
    }
    StringCchPrintfW(attempt.name, ARRAYSIZE(attempt.name), L"HwShareKeepAlive_%ls", guid);
    HANDLE thread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, Attempt::Start, &attempt, 0, nullptr));
    if (!thread) {
        Log(L"临时桌面线程启动失败");
        return Result::Failed;
    }
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    if (attempt.desk && !CloseDesktop(attempt.desk))
        Log(L"临时桌面句柄释放失败 %lu", GetLastError());
    return attempt.result;
}
