#ifndef KEEPER_TEST
#error Monitor tests must be built without live registry watches.
#endif
#include "policy.h"
#include <atomic>
#include <cstdio>
#include <cwchar>

namespace {
enum Switch { On, Off, Busy };
enum Action { Open, Pause, Transfer, Fail, Slow };
std::atomic<Switch> value{ On };
std::atomic<Action> next{ Open };
std::atomic<int> attempts{}, starts{}, cancelled{}, stable{}, offReads{};
std::atomic<ULONGLONG> attemptedAt{};
std::atomic<bool> cleaned{};
int passed;

void check(bool ok, const char* name) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", name);
        ExitProcess(1);
    }
    ++passed;
}
void until(auto ready, const char* name, DWORD timeout = 1000) {
    auto end = GetTickCount64() + timeout;
    while (!ready() && GetTickCount64() < end) Sleep(5);
    check(ready(), name);
}
bool status(const wchar_t* text) {
    const wchar_t* current = CurrentStatus();
    return current && !std::wcscmp(current, text);
}
void publish(Switch change) {
    value = change;
    Refresh();
}
DWORD WINAPI watchdog(void*) {
    Sleep(9500);
    check(false, "monitor timed out");
    return 1;
}
}

State ReadState() {
    auto s = value.load();
    if (s == Off) ++offReads;
    return { true, 1, s == On ? 1 : 0, s == Busy ? 2 : 0 };
}
void Log(const wchar_t* format, ...) {
    if (!std::wcsncmp(format, L"重开稳定", 4)) ++stable;
}
Result Launch(State expected, LONG version, ULONGLONG deadline) {
    attemptedAt = GetTickCount64();
    ++attempts;
    Action action = next.exchange(Open);
    if (action == Pause) Configure(true, false);
    if (action == Transfer) publish(Busy);
    if (!CanStart(expected, ReadState(), Cancelled(version, deadline), true)) {
        ++cancelled;
        return Result::Deferred;
    }
    if (action == Fail) return Result::Failed;
    value = On;
    ++starts;
    if (action == Slow) {
        while (!Cancelled(version, deadline)) Sleep(5);
        Sleep(120);
        cleaned = true;
    }
    return Result::Attempted;
}

int main() {
    HANDLE timeout = CreateThread(nullptr, 0, watchdog, nullptr, 0, nullptr);
    check(timeout != nullptr, "test watchdog");
    CloseHandle(timeout);
    check(StartMonitor(nullptr, false), "start worker");
    until([] { return status(L"已开启"); }, "passive startup");
    publish(Busy);
    until([] { return status(L"分享正在使用"); }, "transfer detected");
    check(attempts == 0, "transfer blocks launch");

    next = Pause;
    auto t = GetTickCount64();
    publish(Off);
    until([] { return cancelled == 1 && status(L"已暂停 · 等待重开"); }, "pause before creation");
    check(attemptedAt >= t + Policy::debounce && starts == 0, "automatic debounce");

    Configure(true, true);
    until([] { return starts == 1 && status(L"正在确认开启"); }, "one shot while paused");
    int reads = offReads;
    publish(Off);
    until([&] { return offReads > reads && status(L"正在确认开启"); }, "short on pulse");
    check(stable == 0 && starts == 1, "pulse never counts as success");
    t = GetTickCount64();
    publish(On);
    until([] { return stable == 1; }, "stable confirmation", Policy::stable + 1000);
    check(GetTickCount64() - t >= Policy::stable && starts == 1, "full stable window");
    publish(Off);
    until([] { return status(L"已暂停 · 等待重开"); }, "pause survives one shot");

    next = Transfer;
    Configure(false, false);
    until([] { return cancelled == 2 && status(L"分享正在使用"); }, "late transfer blocks launch");
    next = Fail;
    publish(Off);
    until([] { return attempts == 4; }, "launch failure");
    Refresh();
    until([] { return status(L"等待重试"); }, "failure backoff");
    for (int i = 0; i < 5; ++i) { Refresh(); Sleep(45); }
    check(attempts == 4 && starts == 1, "notifications respect backoff");

    next = Slow;
    Configure(false, false);
    until([] { return starts == 2; }, "resume opens automatically");
    StopMonitor();
    JoinMonitor();
    check(cleaned && stable == 1 && starts == 2, "exit waits for owned page cleanup");
    std::printf("PASS: %d monitor checks\n", passed);
}
