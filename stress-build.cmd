@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Called by build.cmd after all fast tests. Reuse the same release objects.
set "tests=%~dp0tests"
set "scratch=%CD%\stress-tmp"
if not exist "%scratch%" mkdir "%scratch%" || exit /b 1
set "TEMP=%scratch%"
set "TMP=%scratch%"
set "CODEX_HOME=%scratch%"
set "options=/nologo /subsystem:console"
cl.exe /c /MP4 "%tests%\strip_stress.cpp" "%tests%\side_stress.cpp" "%tests%\feed_stress.cpp" || exit /b 1
link.exe %options% /out:strip_stress.exe strip_stress.obj strip.obj hover.obj dock.obj psapi.lib || exit /b 1
link.exe %options% /out:side_stress.exe side_stress.obj app.obj %base% %ui% pulse.res || exit /b 1
link.exe %options% /out:feed_stress.exe feed_stress.obj %base% %ui% winsqlite3.lib || exit /b 1
echo ---- metrics stress
metrics_test.exe --stress || exit /b 1
echo ---- side route stress
side_route_test.exe --stress || exit /b 1
echo ---- feed stress
feed_stress.exe || exit /b 1
echo ---- side layout and input stress
side_stress.exe 2000 || exit /b 1
echo ---- dual inline stress
strip_stress.exe 200 || exit /b 1
echo ---- UI Automation replay
call "%tests%\uia-stress\run.cmd" "%~dp0." "%CD%\uia-stress" all 4 || exit /b 1
echo ---- UI Automation with native surfaces
set "surfaces=%CD%\surfaces\build"
if not exist "%surfaces%" mkdir "%surfaces%" || exit /b 1
copy /y "%CD%\uia-stress\build\host.exe" "%surfaces%\host.exe" >nul || exit /b 1
cl.exe /c /DPULSE_TEST_SURFACES /I"%~dp0." /Fosurface_probe.obj "%tests%\uia-stress\probe.cpp" || exit /b 1
link.exe %options% /out:"%surfaces%\probe.exe" surface_probe.obj app.obj %base% %ui% pulse.res || exit /b 1
"%surfaces%\host.exe" quick 1 || exit /b 1
"%surfaces%\host.exe" motion 1 || exit /b 1
exit /b 0
