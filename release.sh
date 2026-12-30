#!/bin/bash
# Builds the core for every system into releases/. Needs python3 with "pip install ziglang", and llvm-lipo for the Mac
set -e; cd "$(dirname "$0")"
Z="python3 -m ziglang cc"; F="-O3 -std=gnu99 -fno-sanitize=all -Iinclude -Isrc -shared -s"; B=vertsnes_libretro
rm -rf releases build; mkdir -p build releases/{retropie,linux-64bit,linux-arm64,windows,mac}
$Z -target arm-linux-gnueabihf.2.24 -mcpu=cortex_a72 $F -fPIC -o releases/retropie/$B.so src/*.c
$Z -target x86_64-linux-gnu.2.17 $F -fPIC -o releases/linux-64bit/$B.so src/*.c
$Z -target aarch64-linux-gnu.2.17 $F -fPIC -o releases/linux-arm64/$B.so src/*.c
$Z -target x86_64-windows-gnu $F -o build/$B.dll src/*.c; mv build/$B.dll releases/windows/
for a in x86_64 aarch64; do $Z -target $a-macos.11.0 $F -fPIC -Wl,-install_name,@rpath/$B.dylib -o build/$a.dylib src/*.c; done
$(ls /usr/bin/llvm-lipo* | head -1) -create -output releases/mac/$B.dylib build/x86_64.dylib build/aarch64.dylib
for d in releases/*/; do cp retropie/$B.info $d; done
rm -rf build; (cd releases; sha1sum */$B.[sd]* > SHA1SUMS); ls -la releases/*/$B.[sd]* | awk '{print $5,$9}'
