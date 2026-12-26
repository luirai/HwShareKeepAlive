#include <climits>
#include "common.h"

constexpr auto settings = L"Software\\Huawei\\PCManager\\setting";
constexpr auto usage = L"Software\\Huawei\\PCManager\\HiShare";

static int Number(HKEY key, const wchar_t* name) {
    DWORD value = 0, size = sizeof(value);
    if (key && RegGetValueW(key, nullptr, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS
        && size == sizeof(value) && value <= INT_MAX) return static_cast<int>(value);
    return -1;
}

State ReadState() {
    State s{false, -1, -1, -1};
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, settings, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        s.current = Number(key, L"CurrentHwshareSwitchValue");
        s.remembered = Number(key, L"HwshareSwitchValue");
        RegCloseKey(key);
    }
    if (RegOpenKeyExW(HKEY_CURRENT_USER, usage, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        s.inUse = Number(key, L"useState");
        RegCloseKey(key);
    }
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (scm) {
        SC_HANDLE svc = OpenServiceW(scm, L"MBAMainService", SERVICE_QUERY_STATUS);
        if (svc) {
            SERVICE_STATUS status{};
            s.running = QueryServiceStatus(svc, &status) && status.dwCurrentState == SERVICE_RUNNING;
            CloseServiceHandle(svc);
        }
        CloseServiceHandle(scm);
    }
    return s;
}

namespace {
SRWLOCK lock = SRWLOCK_INIT;
HWND owner;
wchar_t path[MAX_PATH], previous[MAX_PATH], ring[32][256];
unsigned head, used;
bool failed;

bool Append(const wchar_t* line) {
    if (!*path) return false;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(path, GetFileExInfoStandard, &info) &&
        (info.nFileSizeHigh || info.nFileSizeLow >= 512 * 1024) &&
        !MoveFileExW(path, previous, MOVEFILE_REPLACE_EXISTING)) return false;
    char bytes[1024];
    int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, bytes, sizeof(bytes), nullptr, nullptr);
    if (n < 2) return false;
    HANDLE file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD size = static_cast<DWORD>(n - 1), written = 0;
    bool ok = WriteFile(file, bytes, size, &written, nullptr) && written == size;
    CloseHandle(file);
    return ok;
}
}

void InitLog(HWND hwnd) {
    owner = hwnd;
    wchar_t file[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, file, ARRAYSIZE(file));
    if (!n || n >= ARRAYSIZE(file)) return;
    while (n && file[n-1] != L'\\') --n;
    if (!n) return;
    file[n] = 0;
    if (FAILED(StringCchPrintfW(path, ARRAYSIZE(path), L"%skeepalive.log", file)) ||
        FAILED(StringCchPrintfW(previous, ARRAYSIZE(previous), L"%s.1", path))) *path = 0;
}

void Log(const wchar_t* format, ...) {
    wchar_t text[235], line[288];
    va_list args;
    va_start(args, format);
    StringCchVPrintfW(text, ARRAYSIZE(text), format, args);
    va_end(args);
    AcquireSRWLockExclusive(&lock);
    SYSTEMTIME t;
    GetLocalTime(&t);
    TIME_ZONE_INFORMATION tz{};
    DWORD zone = GetTimeZoneInformation(&tz);
    LONG offset = -(tz.Bias + (zone == TIME_ZONE_ID_DAYLIGHT ? tz.DaylightBias : tz.StandardBias));
    LONG mins = offset < 0 ? -offset : offset;
    StringCchPrintfW(line, ARRAYSIZE(line), L"%04u-%02u-%02uT%02u:%02u:%02u.%03u%c%02ld:%02ld %s\r\n",
                     t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,
                     offset < 0 ? L'-' : L'+', mins / 60, mins % 60, text);
    StringCchPrintfW(ring[head], ARRAYSIZE(ring[head]), L"%02u:%02u:%02u  %s\r\n",
                     t.wHour, t.wMinute, t.wSecond, text);
    head = (head + 1) % ARRAYSIZE(ring);
    if (used < ARRAYSIZE(ring)) ++used;
    failed = !Append(line);
    ReleaseSRWLockExclusive(&lock);
    if (owner) PostMessageW(owner, WM_LOG, 0, 0);
}

bool LogFailed() {
    AcquireSRWLockShared(&lock);
    bool value = failed;
    ReleaseSRWLockShared(&lock);
    return value;
}

void LogSnapshot(wchar_t* dst, size_t count) {
    if (!count) return;
    *dst = 0;
    AcquireSRWLockShared(&lock);
    for (unsigned i = used; i > 0; --i) {
        unsigned at = (head + ARRAYSIZE(ring) - i) % ARRAYSIZE(ring);
        if (FAILED(StringCchCopyExW(dst, count, ring[at], &dst, &count, 0))) break;
    }
    ReleaseSRWLockShared(&lock);
}
