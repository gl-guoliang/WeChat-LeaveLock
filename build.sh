#!/usr/bin/env sh
set -eu
cd "$(dirname "$0")"
mkdir -p build
cd build
zig cc -target x86_64-windows-gnu -Os -s -municode -Wl,--subsystem,windows \
  -Wall -Wextra -Werror -Wno-unused-command-line-argument \
  ../src/main.c ../src/app.rc -o WeChatLock.exe \
  -luser32 -lshell32 -lgdi32 -ladvapi32 -lwtsapi32 -lcomctl32 -lole32 -loleaut32
echo "built $(pwd)/WeChatLock.exe"
