@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Called from build.cmd in the output directory, with CL and LINK set.
rem Compile only the test entry points. Reuse the release objects unchanged.
set "tests=%~dp0tests"
cl.exe /c /MP8 "%tests%\week_test.cpp" "%tests%\desktop_test.cpp" "%tests%\side_route_test.cpp" ^
    "%tests%\routing_test.cpp" "%tests%\metrics_test.cpp" ^
    "%tests%\strip_test.cpp" "%tests%\hover_test.cpp" ^
    "%tests%\dock_test.cpp" "%tests%\tracker_test.cpp" "%tests%\benchmark.cpp" || exit /b 1

set "data=metrics.obj routing.obj week.obj"
set "pointer=hover.obj dock.obj"
set "options=/nologo /subsystem:console"
link.exe %options% /out:week_test.exe week_test.obj week.obj || exit /b 1
link.exe %options% /out:desktop_test.exe desktop_test.obj desktop.obj || exit /b 1
link.exe %options% /out:side_route_test.exe side_route_test.obj side_route.obj || exit /b 1
link.exe %options% /out:routing_test.exe routing_test.obj %data% || exit /b 1
link.exe %options% /out:metrics_test.exe metrics_test.obj %data% || exit /b 1
link.exe %options% /out:strip_test.exe strip_test.obj strip.obj %pointer% || exit /b 1
link.exe %options% /out:hover_test.exe hover_test.obj %pointer% || exit /b 1
link.exe %options% /out:dock_test.exe dock_test.obj dock.obj || exit /b 1
link.exe %options% /out:tracker_test.exe tracker_test.obj tracker.obj dock.obj %data% || exit /b 1
rem Build only. Reading the local catalog is explicitly opt-in.
link.exe %options% /out:benchmark.exe benchmark.obj %base% %ui% || exit /b 1
exit /b 0
