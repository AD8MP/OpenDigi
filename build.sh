#!/bin/sh
# Build openrtty.exe on Linux with MinGW-w64 (Debian/Ubuntu: apt install mingw-w64). Only what changed is compiled again.
set -e
cd "$(dirname "$0")"
T=x86_64-w64-mingw32
CXX=$T-g++-posix; command -v $CXX >/dev/null || CXX=$T-g++
B=${BUILD:-build/linux}; OUT=${OPENRTTY_OUT:-openrtty.exe}
mkdir -p $B/shared $B/nomanifest
F="-std=c++17 -O2 -ffunction-sections -fdata-sections -Wall -Wextra -Wno-missing-field-initializers -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -Isrc -MMD"
export CXX F B
ls src/*.cpp src/shared/*.cpp | sed 's/\.cpp$//; s/^src.//' | xargs -P "$(nproc)" -I{} sh -c '
  o=$B/{}.o; d=$B/{}.d
  if [ -f $o ] && [ -f $d ] && [ -z "$(find $(sed "s/^[^:]*://; s/\\\\$//" $d) -newer $o 2>/dev/null | head -1)" ]; then exit 0; fi
  echo "Compiling {}.cpp"; $CXX $F -c src/{}.cpp -o $o || exit 255'
$T-windres -I res res/openrtty.rc -O coff -o $B/res.o
echo > $B/nomanifest/empty.c && $T-gcc -c $B/nomanifest/empty.c -o $B/nomanifest/default-manifest.o
$CXX -B$B/nomanifest/ -municode -mwindows -static -s -Wl,--gc-sections -o "$OUT" $(ls src/*.cpp src/shared/*.cpp | sed "s/\.cpp$/.o/; s|^src|$B|") $B/res.o \
  -lgdiplus -lwinmm -lwinhttp -lcomctl32 -lws2_32 -lsetupapi -lshlwapi -luxtheme -lole32 -luuid -lcomdlg32 -lshell32 -lgdi32 -luser32 -ladvapi32 -lcrypt32
echo "Built $OUT"
