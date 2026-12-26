#include "policy.h"
#include <cstdio>
#include <cwchar>

int checks;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } ++checks; } while (0)

int main() {
    constexpr State expired{true,1,0,0}, off{true,0,0,0}, on{true,1,1,0}, busy{true,1,0,2};
    CHECK(CanStart(expired, expired, false, true));
    CHECK(CanStart(off, off, false, true));
    CHECK(!CanStart(expired, off, false, true));
    CHECK(!CanStart(off, expired, false, true));
    CHECK(!CanStart(expired, expired, true, true));
    CHECK(!CanStart(expired, expired, false, false));
    State unsafe[] = {on, busy, {true,0,1,0},{true,1,-1,0},{true,2,0,0},{true,-1,0,0},
                      {false,1,0,0},{true,1,0,-1},{true,0,0,1}};
    for (auto state : unsafe) {
        CHECK(!CanStart(state, expired, false, true));
        CHECK(!CanStart(expired, state, false, true));
        if (state.inUse || !state.running) CHECK(!CanClose(state, true, true));
    }
    CHECK(CanClose(on, true, true) && CanClose(off, true, true));
    CHECK(!CanClose(on, false, true) && !CanClose(on, true, false));
    Policy p;
    p.observe(expired, 0);
    CHECK(p.offSince == 0 && p.delay(expired, 0, false, false, true) == Policy::debounce);
    p.observe(off, 100);
    CHECK(p.delay(off, 100, true, true, true) == Policy::debounce);
    CHECK(p.delay(off, 250, false, false, true) == 0);
    CHECK(p.delay(off, 300, true, false, false) == Policy::fallback);
    p.observe(busy, 400);
    CHECK(p.delay(busy, 700, false, true, true) > 0);
    p.observe(expired, 800);
    CHECK(p.delay(expired, 801, false, false, true) == 149);
    CHECK(p.failure(1000) == 10);
    CHECK(p.delay(expired, 10999, false, false, true) == 1);
    CHECK(p.delay(expired, 11000, false, false, true) == 0);
    CHECK(p.delay(expired, 1200, true, true, true) == 0);
    CHECK(p.failure(11000) == 20 && p.failure(31000) == 40 && p.failure(71000) == 80);
    CHECK(p.failure(151000) == 120 && p.failure(271000) == 120);
    CHECK(!p.observe(on, 391000));
    CHECK(p.delay(on, 391000, false, false, true) == Policy::stable);
    CHECK(!p.observe(off, 392586) && p.offSince == 0 && p.failure(392586) == 120);
    CHECK(!p.observe(on, 513000) && !p.observe(on, 515199));
    CHECK(p.observe(on, 515200) && p.offSince == Policy::none && p.retry == 0);
    CHECK(p.failure(1114000) == 10);

    // Tests run from their own output directory, never the installed application's folder.
    InitLog(nullptr);
    wchar_t snapshot[32 * 256 + 1];
    HANDLE block = CreateFileW(L"keepalive.log", GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    CHECK(block != INVALID_HANDLE_VALUE);
    for (int i = 1; i <= 33; ++i) Log(L"测试 %03d", i);
    CHECK(LogFailed());
    LogSnapshot(snapshot, ARRAYSIZE(snapshot));
    CHECK(!std::wcsstr(snapshot,L"测试 001") && std::wcsstr(snapshot,L"测试 002") && std::wcsstr(snapshot,L"测试 033"));
    CloseHandle(block);
    Log(L"恢复日志写入");
    CHECK(!LogFailed());
    std::printf("PASS: %d safety, policy and logging checks\n", checks);
}
