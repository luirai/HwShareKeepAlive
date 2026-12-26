#pragma once
#include <windows.h>
#include <strsafe.h>

constexpr UINT WM_STATUS = WM_APP + 1, WM_LOG = WM_APP + 2, WM_STOPPED = WM_APP + 3;
void InitLog(HWND hwnd);
void Log(const wchar_t* format, ...);
bool LogFailed();
void LogSnapshot(wchar_t* dst, size_t count);

bool StartMonitor(HWND hwnd, bool paused);
void Configure(bool paused, bool once);
void Refresh();
void Interrupt();
void StopMonitor();
void JoinMonitor();
bool Cancelled(LONG version, ULONGLONG deadline);
void Display(const wchar_t* staticText);

struct State {
    bool running;
    int current, remembered, inUse;
    bool enabled() const { return running && current == 1 && remembered == 1; }
    bool off() const { return running && (current == 0 || current == 1) && remembered == 0; }
    bool canOpen() const { return off() && inUse == 0; }
    bool operator==(const State&) const = default;
};

inline bool CanStart(State expected, State latest, bool cancelled, bool available) {
    return !cancelled && available && expected.canOpen() && latest.canOpen()
        && expected.current == latest.current;
}
inline bool CanClose(State latest, bool alive, bool unique) {
    return alive && unique && latest.running && latest.inUse == 0;
}

State ReadState();
enum class Result { Attempted, Deferred, Failed };
Result Launch(State expected, LONG version, ULONGLONG deadline);
const wchar_t* CurrentStatus();
