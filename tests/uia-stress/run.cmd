@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Usage: run.cmd [source root] [output dir] [all|quick|full|edges|latency|slow|motion|loaded|build] [loops]
set "src=%~f1"
if not defined src for %%d in ("%~dp0..\..") do set "src=%%~fd"
set "out=%~f2"
if not defined out set "out=%src%\bin\uia-stress"
set "mode=%~3"
if not defined mode set "mode=all"
set "loops=%~4"
if not defined loops set "loops=4"
set "selected="
for %%g in (all quick full edges latency slow motion loaded build) do if /i "%mode%"=="%%g" set "selected=%%g"
if not defined selected goto usage
set "mode=%selected%"
if not exist "%src%\tracker.cpp" goto usage
if not exist "%out%\build" (
    mkdir "%out%\build" || exit /b 1
)
pushd "%out%\build" || exit /b 1
set "TEMP=%CD%"
set "TMP=%CD%"
set "fw=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319"
set "status=1"
if not exist "%fw%\csc.exe" (
    echo Missing .NET Framework x64 C# compiler.
    goto finish
)
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" (
    call :setup || goto finish
)
set "CL=/nologo /utf-8 /std:c++17 /EHsc /MT /O2 /W4 /DNOMINMAX /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00 /D_CRT_SECURE_NO_WARNINGS"
set "LINK=/nologo /incremental:no /subsystem:console"
cl.exe /c /MP5 /I"%src%\." "%~dp0probe.cpp" "%src%\tracker.cpp" "%src%\dock.cpp" ^
    "%src%\routing.cpp" "%src%\metrics.cpp" "%src%\week.cpp" || goto finish
link.exe /out:probe.exe probe.obj tracker.obj dock.obj routing.obj metrics.obj week.obj ^
    user32.lib shell32.lib ole32.lib oleaut32.lib uuid.lib advapi32.lib gdi32.lib || goto finish
"%fw%\csc.exe" /nologo /platform:x64 /optimize+ /out:host.exe /r:"%fw%\System.Xaml.dll" ^
    /r:"%fw%\WPF\WindowsBase.dll" /r:"%fw%\WPF\PresentationCore.dll" ^
    /r:"%fw%\WPF\PresentationFramework.dll" /r:"%fw%\WPF\UIAutomationTypes.dll" ^
    /r:"%fw%\WPF\UIAutomationProvider.dll" "%~dp0host.cs" || goto finish
set "status=0"
if /i "%mode%"=="build" goto finish
if /i "%mode%"=="all" (
    rem The first 14 full stages already include the quick suite.
    for %%g in (full edges latency slow motion loaded) do call :run %%g
) else (
    call :run %mode%
)
:finish
popd
exit /b %status%

:setup
set "wherevs=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%wherevs%" exit /b 1
set "vs="
for /f "usebackq tokens=*" %%p in (`"%wherevs%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vs=%%p"
if not defined vs exit /b 1
call "%vs%\VC\Auxiliary\Build\vcvars64.bat" >nul
exit /b %errorlevel%

:run
set "arg=1"
if /i "%~1"=="full" set "arg=%loops%"
echo Running %~1 ...
"%CD%\host.exe" "%~1" "%arg%" >"%out%\%~1.log" 2>&1
set "rc=%errorlevel%"
type "%out%\%~1.log"
if "%rc%"=="0" exit /b 0
if not "%rc%"=="2" (
    set "status=1"
) else if "%status%"=="0" set "status=2"
exit /b 0

:usage
echo Usage: run.cmd [source root] [output dir] [all^|quick^|full^|edges^|latency^|slow^|build] [loops]
exit /b 1
