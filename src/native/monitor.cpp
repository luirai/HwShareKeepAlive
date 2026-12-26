#include "policy.h"
#include <process.h>
#include <atomic>

namespace {
HWND tray;
HANDLE wake, worker;
std::atomic<const wchar_t*> status{L"读取状态中"};
SRWLOCK gate = SRWLOCK_INIT;
struct Options {
    LONG version;
    bool paused, stop, resume;
    ULONGLONG deadline;
} options;

// One monitor thread owns the subscriptions. Arm before reading, including after key replacement.
struct Watch {
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HKEY key = nullptr;
    void reset() {
        if (key) RegCloseKey(key);
        key = nullptr;
        if (event) ResetEvent(event);
    }
    bool arm(const wchar_t* name) {
#ifndef KEEPER_TEST
        if (key) return true;
        if (event && RegOpenKeyExW(HKEY_CURRENT_USER, name, 0, KEY_NOTIFY, &key) == ERROR_SUCCESS) {
            if (RegNotifyChangeKeyValue(key, FALSE, REG_NOTIFY_CHANGE_LAST_SET, event, TRUE) == ERROR_SUCCESS)
                return true;
            reset();
        }
#else
        (void)name;
#endif
        return false;
    }
    ~Watch() {
        reset();
        if (event) CloseHandle(event);
    }
};

const wchar_t* Text(State s, bool paused) {
    if (!s.running) return paused ? L"已暂停 · 等待电脑管家服务" : L"等待电脑管家服务";
    if (s.inUse > 0) return paused ? L"已暂停 · 分享正在使用" : L"分享正在使用";
    if (s.enabled()) return paused ? L"已暂停 · 已开启" : L"已开启";
    if (s.canOpen()) return paused ? L"已暂停 · 等待重开" : L"等待重开";
    return paused ? L"已暂停 · 等待状态确认" : L"等待状态确认";
}

struct Monitor {
    Policy policy;
    State last{false, -2, -2, -2};
    ULONGLONG started = 0, verifyUntil = 0;

    DWORD failed(ULONGLONG now) {
        verifyUntil = 0;
        DWORD seconds = policy.failure(now);
        Log(L"未确认开启，%lu 秒后重试", seconds);
        Display(L"等待重试");
        return seconds * 1000 < Policy::normal ? seconds * 1000 : Policy::normal;
    }

    DWORD step(bool watching) {
        State state = ReadState();
        auto now = GetTickCount64();
        AcquireSRWLockExclusive(&gate);
        if (state.enabled() || now >= options.deadline) options.deadline = 0;
        Options opt = options;
        options.resume = false;
        ReleaseSRWLockExclusive(&gate);
        if (opt.stop) return INFINITE;
        if (opt.resume) policy.reset();
        if (state != last) {
            Log(L"service=%s current=%d remembered=%d useState=%d",
                state.running ? L"running" : L"unavailable", state.current, state.remembered, state.inUse);
            last = state;
        }
        auto off = policy.offSince;
        bool stable = policy.observe(state, now);
        if (verifyUntil) {
            if (stable) {
                Log(L"重开稳定 postExitReadMs=%llu offToPostExitReadMs=%llu stableMs=%llu",
                    policy.firstOn - started, policy.firstOn - off, now - policy.firstOn);
                verifyUntil = 0;
            } else {
                if (!state.enabled() && now >= verifyUntil) return failed(now);
                Display(L"正在确认开启");
                if (!state.enabled()) return 150;
            }
        }
        DWORD delay = policy.delay(state, now, opt.paused, opt.deadline != 0, watching);
        if (delay) {
            if (!verifyUntil) {
                if (!opt.paused && !opt.deadline && state.canOpen() && now < policy.retry)
                    Display(L"等待重试");
                else Display(Text(state, opt.paused && !opt.deadline));
            }
            if (opt.deadline && opt.deadline - now < delay) delay = static_cast<DWORD>(opt.deadline - now);
            return delay;
        }

        if (Cancelled(opt.version, opt.deadline)) return 1;
        started = GetTickCount64();
        Result outcome = Launch(state, opt.version, opt.deadline);
        if (outcome == Result::Deferred) return opt.deadline ? 500 : 2500;
        AcquireSRWLockExclusive(&gate);
        if (options.version == opt.version) options.deadline = 0;
        ReleaseSRWLockExclusive(&gate);
        if (outcome == Result::Failed) return failed(GetTickCount64());
        // The full confirmation interval starts AFTER cleanup, even after a long transfer.
        verifyUntil = GetTickCount64() + 2400;
        return 1;
    }
};

unsigned __stdcall Run(void*) {
    Watch settings, usage;
    HANDLE events[] = {wake, settings.event, usage.event};
    Monitor monitor;
    int previous = -1;
    for (;;) {
        bool a = settings.arm(L"Software\\Huawei\\PCManager\\setting");
        bool b = usage.arm(L"Software\\Huawei\\PCManager\\HiShare");
        bool watching = a && b;
        if (previous != int(watching)) {
            Log(watching ? L"状态通知已接通，15 秒兜底" : L"状态通知不可用，切换定时检查");
            previous = int(watching);
        }
        DWORD ms = monitor.step(watching);
        if (ms == INFINITE) break;
        if (!watching && ms > Policy::fallback) ms = Policy::fallback;
        DWORD signal = WaitForMultipleObjects(settings.event && usage.event ? 3 : 1, events, FALSE, ms);
        if (signal == WAIT_OBJECT_0 + 1 || signal == WAIT_OBJECT_0 + 2) {
            (signal == WAIT_OBJECT_0 + 1 ? settings : usage).reset();
            WaitForSingleObject(wake, 45); // Coalesce PC Manager registry writes.
        } else if (signal == WAIT_FAILED) {
            settings.reset();
            usage.reset();
            WaitForSingleObject(wake, Policy::fallback);
        }
    }
    if (tray) PostMessageW(tray, WM_STOPPED, 0, 0);
    return 0;
}
}

const wchar_t* CurrentStatus() { return status.load(); }

void Display(const wchar_t* text) {
    if (lstrcmpW(CurrentStatus(), text) == 0) return;
    status.store(text);
    Log(L"状态 %s", text);
    if (tray) PostMessageW(tray, WM_STATUS, 0, 0);
}

bool Cancelled(LONG version, ULONGLONG deadline) {
    AcquireSRWLockShared(&gate);
    bool cancel = options.stop || version != options.version;
    ReleaseSRWLockShared(&gate);
    return cancel || (deadline && GetTickCount64() >= deadline);
}

bool StartMonitor(HWND hwnd, bool paused) {
    tray = hwnd;
    options.paused = paused;
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!wake) return false;
    worker = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, Run, nullptr, 0, nullptr));
    if (!worker) { CloseHandle(wake); wake = nullptr; return false; }
    return true;
}

void Refresh() { if (wake) SetEvent(wake); }

void Configure(bool paused, bool once) {
    AcquireSRWLockExclusive(&gate);
    ++options.version;
    options.paused = paused;
    options.deadline = once ? GetTickCount64() + 30000 : 0;
    options.resume = !paused && !once;
    ReleaseSRWLockExclusive(&gate);
    Refresh();
}

static void Cancel(bool stop) {
    AcquireSRWLockExclusive(&gate);
    ++options.version;
    options.stop |= stop;
    options.deadline = 0;
    ReleaseSRWLockExclusive(&gate);
    Refresh();
}

void Interrupt() { Cancel(false); }
void StopMonitor() { Cancel(true); }
void JoinMonitor() {
    WaitForSingleObject(worker, INFINITE);
    CloseHandle(worker);
    CloseHandle(wake);
    worker = wake = nullptr;
}
