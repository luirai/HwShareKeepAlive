// Exercise just the real RequestClose path against our own invisible windows.
#include "launch.cpp"
#include <cstdio>

static State state{ true, 1, 1, 0 };
State ReadState() { return state; }
void Log(const wchar_t*, ...) {}
void Display(const wchar_t*) {}
bool Cancelled(LONG, ULONGLONG) { return true; }

namespace {
HDESK desktop;
#define CHECK(test) do { if (!(test)) return __LINE__; } while (false)
unsigned __stdcall Exercise(void*) {
    GUID id;
    wchar_t guid[40], name[96];
    CHECK(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, guid, ARRAYSIZE(guid)));
    CHECK(SUCCEEDED(StringCchPrintfW(name, ARRAYSIZE(name), L"HwShareKeepAlive_Test_%ls", guid)));
    desktop = CreateDesktopW(name, nullptr, nullptr, 0, 0xC7, nullptr);
    CHECK(desktop && SetThreadDesktop(desktop));

    WNDCLASSW cls{};
    cls.lpfnWndProc = DefWindowProcW;
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = L"RightSendMainPage";
    CHECK(RegisterClassW(&cls));
    auto create = [&](const wchar_t* type) {
        return CreateWindowExW(0, type, L"", WS_POPUP, 0, 0, 8, 8, nullptr, nullptr, cls.hInstance, nullptr);
    };
    PROCESS_INFORMATION self{};
    self.hProcess = GetCurrentProcess();
    self.dwProcessId = GetCurrentProcessId();
    MSG msg{};
    auto rejected = [&] {
        return !RequestClose(desktop, self) && !PeekMessageW(&msg, nullptr, WM_CLOSE, WM_CLOSE, PM_REMOVE);
    };
    HWND other = create(L"STATIC");
    CHECK(other && rejected());
    HWND page = create(cls.lpszClassName);
    CHECK(page && !IsWindowVisible(page));
    self.dwProcessId = 0;
    CHECK(rejected());
    self.dwProcessId = GetCurrentProcessId();
    state.inUse = 2;
    CHECK(rejected());
    state.inUse = -1;
    CHECK(rejected());
    state.inUse = 0;
    state.running = false;
    CHECK(rejected());
    state.running = true;
    HWND second = create(cls.lpszClassName);
    CHECK(second && rejected() && DestroyWindow(second));
    EnableWindow(page, FALSE);
    CHECK(rejected());
    EnableWindow(page, TRUE);
    CHECK(RequestClose(desktop, self));
    CHECK(PeekMessageW(&msg, nullptr, WM_CLOSE, WM_CLOSE, PM_REMOVE) && msg.hwnd == page);
    DispatchMessageW(&msg);
    CHECK(!IsWindow(page) && IsWindow(other) && DestroyWindow(other));
    CHECK(UnregisterClassW(cls.lpszClassName, cls.hInstance));
    return 0;
}
#undef CHECK
}

int main() {
    HANDLE thread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, Exercise, nullptr, 0, nullptr));
    if (!thread) return 1;
    DWORD line = 1;
    if (WaitForSingleObject(thread, INFINITE) == WAIT_OBJECT_0) GetExitCodeThread(thread, &line);
    CloseHandle(thread);
    if (desktop && !CloseDesktop(desktop)) return 2;
    if (line) {
        std::fprintf(stderr, "FAIL: desktop test line %lu\n", line);
        return 1;
    }
    std::puts("PASS: isolated desktop close checks");
}
