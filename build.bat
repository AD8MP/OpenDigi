@echo off
rem Build openrtty.exe (native Win32) with MinGW-w64 g++. Output: openrtty.exe in this folder.
setlocal
cd /d "%~dp0"
where g++ >nul 2>nul
if errorlevel 1 set "PATH=%LOCALAPPDATA%\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.POSIX.UCRT_Microsoft.Winget.Source_8wekyb3d8bbwe\mingw64\bin;%PATH%"
where g++ >nul 2>nul || (echo g++ not found - install MinGW-w64 ^(winget install BrechtSanders.WinLibs.POSIX.UCRT^) & exit /b 1)
if not exist build\shared mkdir build\shared
rem OPENRTTY_OUT: write the exe somewhere else, for example while openrtty.exe is running
if defined OPENRTTY_OUT (set "OUT=%OPENRTTY_OUT%") else (set OUT=openrtty.exe)
set CXXFLAGS=-std=c++17 -O2 -ffunction-sections -fdata-sections -Wall -Wextra -Wno-missing-field-initializers -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -Isrc
set SRCS=shared/util shared/ui shared/night shared/net shared/cat shared/radios_gen shared/rigctl shared/rigdata shared/rigdata_gen shared/bands shared/unzip modem psk store backup guide contest radio engine olb lookup callbook splash app_ui app dialogs main
set OBJS=
for %%f in (%SRCS%) do (
  echo Compiling %%f.cpp
  g++ %CXXFLAGS% -c src/%%f.cpp -o build/%%f.o || exit /b 1
  call set "OBJS=%%OBJS%% build/%%f.o"
)
echo Compiling resources
windres -I res res\openrtty.rc -O coff -o build\openrtty_res.o || exit /b 1
rem MinGW links its own default manifest; an empty stand-in lets ours (visual styles, DPI, UTF-8) be the only one
if not exist build\nomanifest\default-manifest.o (
  if not exist build\nomanifest mkdir build\nomanifest
  echo.> build\nomanifest\empty.c
  gcc -c build\nomanifest\empty.c -o build\nomanifest\default-manifest.o || exit /b 1
)
echo Linking %OUT%
g++ -Bbuild\nomanifest\ -municode -mwindows -static -s -Wl,--gc-sections -o %OUT% %OBJS% build\openrtty_res.o ^
  -lgdiplus -lwinmm -lwinhttp -lcomctl32 -lws2_32 -lsetupapi -lshlwapi -luxtheme -lole32 -luuid -lcomdlg32 -lshell32 -lgdi32 -luser32 -ladvapi32 -lcrypt32 || exit /b 1
echo Built %OUT%
