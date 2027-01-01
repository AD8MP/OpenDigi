#!/bin/sh
# Build the installer, OpenDigi-Setup-x.y.z.zip in the folder above, from the opendigi.exe built before it (run ../build.sh first).
set -e
cd "$(dirname "$0")"
T=x86_64-w64-mingw32; CXX=$T-g++-posix; command -v $CXX >/dev/null || CXX=$T-g++
VER=$(sed -n 's/^#define APP_VERSION "\(.*\)".*/\1/p' ../src/store.h)
mkdir -p build/nomanifest
printf '#define VER_TEXT "%s"\n#define VER_WIDE L"%s"\n#define VER_NUM %s,0\n' "$VER" "$VER" "$(echo "$VER" | tr . ,)" > build/version.h
crlf() { sed "s/\r$//; s/@VERSION@/$VER/g; s/$/\r/" "$1" > "build/$2"; }
crlf README.txt README.txt; crlf ../LICENSE LICENSE.txt; crlf ../THIRD-PARTY-NOTICES.txt THIRD-PARTY-NOTICES.txt
echo > build/nomanifest/empty.c && $T-gcc -c build/nomanifest/empty.c -o build/nomanifest/default-manifest.o
F="-std=c++17 -O2 -Wall -Wextra -Wno-missing-field-initializers -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -static -s -Bbuild/nomanifest/ -municode -mwindows"
L="-lversion -lcomctl32 -lole32 -luuid -lshell32 -lgdi32 -luser32 -ladvapi32"
$T-windres -DUNINSTALL setup.rc -O coff -o build/uninstall_res.o
$CXX $F -DUNINSTALL -o build/uninstall.exe setup.cpp build/uninstall_res.o $L
$T-windres setup.rc -O coff -o build/setup_res.o
$CXX $F -o "build/OpenDigi-Setup-$VER.exe" setup.cpp build/setup_res.o $L
rm -f "../OpenDigi-Setup-$VER.zip"
(cd build && zip -q -9 "../../OpenDigi-Setup-$VER.zip" "OpenDigi-Setup-$VER.exe" README.txt)
echo "Built OpenDigi-Setup-$VER.zip"
