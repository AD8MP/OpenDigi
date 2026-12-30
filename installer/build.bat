@echo off
rem Build the installer, OpenRTTY-Setup-x.y.z.zip in the folder above, from the openrtty.exe built before it (run ..\build.bat first).
setlocal
cd /d "%~dp0"
where g++ >nul 2>nul
if errorlevel 1 set "PATH=%LOCALAPPDATA%\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.POSIX.UCRT_Microsoft.Winget.Source_8wekyb3d8bbwe\mingw64\bin;%PATH%"
where g++ >nul 2>nul || (echo g++ not found - see ..\build.bat & exit /b 1)
if not exist build\nomanifest mkdir build\nomanifest
for /f "tokens=3" %%v in ('findstr /b /c:"#define APP_VERSION" ..\src\store.h') do set VER=%%~v
if not defined VER exit /b 1
> build\version.h echo #define VER_TEXT "%VER%"
>> build\version.h echo #define VER_WIDE L"%VER%"
>> build\version.h echo #define VER_NUM %VER:.=,%,0
powershell -NoProfile -Command "foreach ($p in @(@('README.txt','README.txt'),@('..\LICENSE','LICENSE.txt'),@('..\THIRD-PARTY-NOTICES.txt','THIRD-PARTY-NOTICES.txt'))) { $t = [IO.File]::ReadAllText((Resolve-Path $p[0])).Replace([string][char]13,'').Replace([string][char]10,[string][char]13+[char]10).Replace('@VERSION@','%VER%'); [IO.File]::WriteAllText((Join-Path (Get-Location) ('build\' + $p[1])), $t) }" || exit /b 1
echo.> build\nomanifest\empty.c
gcc -c build\nomanifest\empty.c -o build\nomanifest\default-manifest.o || exit /b 1
set FLAGS=-std=c++17 -O2 -Wall -Wextra -Wno-missing-field-initializers -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -static -s -Bbuild\nomanifest\ -municode -mwindows
set LIBS=-lversion -lcomctl32 -lole32 -luuid -lshell32 -lgdi32 -luser32 -ladvapi32
windres -DUNINSTALL setup.rc -O coff -o build\uninstall_res.o || exit /b 1
g++ %FLAGS% -DUNINSTALL -o build\uninstall.exe setup.cpp build\uninstall_res.o %LIBS% || exit /b 1
windres setup.rc -O coff -o build\setup_res.o || exit /b 1
g++ %FLAGS% -o build\OpenRTTY-Setup-%VER%.exe setup.cpp build\setup_res.o %LIBS% || exit /b 1
powershell -NoProfile -Command "Compress-Archive -Force -Path 'build\OpenRTTY-Setup-%VER%.exe','build\README.txt' -DestinationPath '..\OpenRTTY-Setup-%VER%.zip'" || exit /b 1
echo Built OpenRTTY-Setup-%VER%.zip
