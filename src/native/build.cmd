@echo off
setlocal
set "SRC=%~dp0"
for %%a in ("%SRC%..\..") do set "ROOT=%%~fa"
set "OUT=%ROOT%\_wip\build"
if not exist "%OUT%" mkdir "%OUT%" || exit /b 1
set "TMP=%OUT%"
set "TEMP=%OUT%"
set "VSCMD_SKIP_SENDTELEMETRY=1"
for /f "tokens=*" %%i in ('"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath') do set "VSROOT=%%i"
if not defined VSROOT exit /b 1
call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -no_logo -arch=x64 -host_arch=x64 || exit /b 1
pushd "%OUT%" || exit /b 1
set "FLAGS=/nologo /std:c++20 /permissive- /W4 /WX /utf-8 /MT /O1 /Gw /guard:cf /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00"
set "LD=/INCREMENTAL:NO /OPT:REF,ICF /DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA /CETCOMPAT /guard:cf"
rc /nologo /i "%SRC%." /fo version.res "%SRC%version.rc" || goto fail
cl %FLAGS% /I"%SRC%." "%ROOT%\tests\policy_tests.cpp" "%SRC%platform.cpp" advapi32.lib user32.lib /Fe:policy_tests.exe /link %LD% || goto fail
policy_tests.exe || goto fail
cl %FLAGS% /DKEEPER_TEST /I"%SRC%." "%ROOT%\tests\monitor_tests.cpp" "%SRC%monitor.cpp" user32.lib advapi32.lib /Fe:monitor_tests.exe /link %LD% || goto fail
monitor_tests.exe || goto fail
cl %FLAGS% /I"%SRC%." "%ROOT%\tests\desktop_tests.cpp" user32.lib /Fe:desktop_tests.exe /link %LD% || goto fail
desktop_tests.exe || goto fail
cl %FLAGS% /I"%SRC%." "%ROOT%\tests\tray_tests.cpp" "%SRC%platform.cpp" /Fe:tray_tests.exe /link /SUBSYSTEM:CONSOLE %LD% || goto fail
tray_tests.exe || goto fail
cl %FLAGS% "%SRC%tray.cpp" "%SRC%monitor.cpp" "%SRC%platform.cpp" "%SRC%launch.cpp" version.res /Fe:HwShareKeepAlive.exe /link /SUBSYSTEM:WINDOWS %LD% || goto fail
dumpbin /nologo /imports HwShareKeepAlive.exe > imports.txt || goto fail
findstr /i "CreateDesktopW" imports.txt >nul || goto fail
findstr /i "mscoree.dll vcruntime msvcp SendInput mouse_event keybd_event SetCursorPos SetPhysicalCursorPos SwitchDesktop SetWindowsHookEx AttachThreadInput" imports.txt && goto fail
popd
exit /b 0
:fail
popd
exit /b 1
