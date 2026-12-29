@echo off
rem Build ShellBagsExplorer with MinGW-w64 (g++ and windres on PATH)
if not exist build mkdir build
windres -I res res\app.rc -O coff -o build\app.res.o || exit /b 1
g++ -std=c++17 -O2 -DNDEBUG -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -municode -mwindows -static -s -o build\ShellBagsExplorer.exe src\core\hive.cpp src\core\shellitem.cpp src\core\guids.cpp src\core\bags.cpp src\win\main.cpp src\win\acquire.cpp src\win\status.cpp build\app.res.o -lshlwapi -lshell32 -lgdi32 -luser32 -ladvapi32 -ldwmapi -ld2d1 -ldwrite -lwindowscodecs -lsecur32 -lole32 -luuid || exit /b 1
del build\app.res.o
echo Built build\ShellBagsExplorer.exe
