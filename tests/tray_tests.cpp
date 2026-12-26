// Exercise the real menu handlers against in-memory values, never the user's startup key.
#include "common.h"
#include <shellapi.h>
#include <wtsapi32.h>
#include <cstdio>
#include <cwchar>

namespace {
DWORD kind = REG_NONE, valueBytes, pauseValue, writes;
wchar_t command[MAX_PATH + 2];
bool monitorPaused;
LSTATUS Open(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY key) {
    *key = HKEY_CURRENT_USER;
    return ERROR_SUCCESS;
}
LSTATUS Query(HKEY, LPCWSTR, LPDWORD, LPDWORD type, LPBYTE data, LPDWORD size) {
    if (!kind) return ERROR_FILE_NOT_FOUND;
    if (*size < valueBytes) return ERROR_MORE_DATA;
    *size = valueBytes;
    *type = kind;
    CopyMemory(data, command, valueBytes);
    return ERROR_SUCCESS;
}
LSTATUS Write(HKEY, LPCWSTR, DWORD, DWORD type, const BYTE* data, DWORD size) {
    if (size > sizeof(command)) return ERROR_MORE_DATA;
    ++writes;
    kind = type;
    valueBytes = size;
    CopyMemory(command, data, size);
    return ERROR_SUCCESS;
}
LSTATUS Remove(HKEY, LPCWSTR) { ++writes; kind = REG_NONE; return ERROR_SUCCESS; }
LSTATUS ReadPref(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID data, LPDWORD) {
    *static_cast<DWORD*>(data) = pauseValue;
    return ERROR_SUCCESS;
}
LSTATUS SavePref(HKEY, LPCWSTR, LPCWSTR, DWORD, LPCVOID data, DWORD) {
    pauseValue = *static_cast<const DWORD*>(data);
    return ERROR_SUCCESS;
}
}

#define RegOpenKeyExW Open
#define RegQueryValueExW Query
#define RegSetValueExW Write
#define RegDeleteValueW Remove
#define RegCloseKey(key) ((void)(key))
#define RegGetValueW ReadPref
#define RegSetKeyValueW SavePref
#include "tray.cpp"

void Configure(bool pause, bool) { monitorPaused = pause; }
bool StartMonitor(HWND, bool) { return false; }
void Refresh() {}
void Interrupt() {}
void StopMonitor() {}
void JoinMonitor() {}
const wchar_t* CurrentStatus() { return L""; }

#define CHECK(test) do { if (!(test)) { std::printf("FAIL tray test line %d\n", __LINE__); return 1; } } while (0)

int main() {
    CHECK(!ReadPause());
    TogglePause();
    CHECK(ReadPause() && monitorPaused && paused);
    TogglePause();
    CHECK(!ReadPause() && !monitorPaused && !paused);
    CHECK(StartupFlags(false) == MF_UNCHECKED && !writes);
    CHECK(StartupFlags(true) == MF_CHECKED && writes == 1 && kind == REG_SZ);
    CHECK(StartupFlags(false) == MF_CHECKED && command[0] == L'"');
    CHECK(StartupFlags(true) == MF_UNCHECKED && writes == 2 && !kind);

    kind = REG_SZ;
    command[1] = L'?';
    CHECK(StartupFlags(true) == MF_GRAYED && writes == 2);
    kind = REG_EXPAND_SZ;
    CHECK(StartupFlags(true) == MF_GRAYED && writes == 2);
    kind = REG_SZ;
    valueBytes = sizeof(command) + 2;
    CHECK(StartupFlags(true) == MF_GRAYED && writes == 2);
    std::puts("PASS: tray preferences and startup ownership");
}
