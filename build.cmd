@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "src=%~dp0"
set "out=%~f1"
if not defined out set "out=%src%bin"
if not defined VSCMD_VER (
    set "wherevs=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    call :setup || exit /b 1
)
if not exist "%out%" mkdir "%out%"
pushd "%out%" || exit /b 1
set "CL=/nologo /utf-8 /std:c++17 /EHsc /MT /O2 /Gy /W4 /DNOMINMAX /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00 /D_CRT_SECURE_NO_WARNINGS"
set "LINK=/nologo /opt:ref /opt:icf /incremental:no /manifest:no user32.lib shell32.lib ole32.lib oleaut32.lib dwmapi.lib gdi32.lib advapi32.lib uuid.lib"
set "base=metrics.obj week.obj routing.obj desktop.obj side_route.obj dock.obj hover.obj tracker.obj strip.obj feed.obj"
set "ui=window.obj paint.obj layout.obj pages.obj flyout.obj side_ui.obj route_ui.obj"
rc.exe /nologo /i "%src%." /fo pulse.res "%src%pulse.rc" || goto error
cl.exe /c /MP8 "%src%*.cpp" || goto error
link.exe /subsystem:windows /out:"Codex Pulse.exe" main.obj app.obj %base% %ui% pulse.res || goto error
if /i "%~2"=="test" (
    call "%src%test-build.cmd" || goto error
    cl.exe /c "%src%tests\app_test.cpp" || goto error
    link.exe /subsystem:console /out:app_test.exe app_test.obj app.obj %base% %ui% pulse.res || goto error
    for %%t in (week desktop side_route routing metrics dock hover tracker strip app) do (
        echo ---- %%t
        "%%t_test.exe" || goto error
    )
    if /i "%~3"=="stress" (
        call "%src%stress-build.cmd" || goto error
    )
)
echo OK - "%out%\Codex Pulse.exe"
popd
exit /b 0
:setup
if not exist "%wherevs%" exit /b 1
for /f "usebackq tokens=*" %%p in (`"%wherevs%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vs=%%p"
if not defined vs exit /b 1
call "%vs%\VC\Auxiliary\Build\vcvars64.bat" >nul
exit /b %errorlevel%
:error
popd
exit /b 1
