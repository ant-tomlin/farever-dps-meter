#!/bin/bash
# needs: pip install ziglang ; PY=<python with ziglang>
set -e; cd "$(dirname "$0")"; mkdir -p build; M=third_party; Z="${PY:-python3} -m ziglang"
F="-target x86_64-windows-gnu -O2 -s -std=c++17 -Wall -Wno-unused-function -I$M/include"
for f in hook buffer trampoline hde/hde64; do $Z cc -target x86_64-windows-gnu -O2 -c $M/src/$f.c -o build/$(basename $f).o; done
O="build/hook.o build/buffer.o build/trampoline.o build/hde64.o"
$Z c++ $F -shared -o build/dinput8.dll src/meter.cpp src/dinput8.def $O -lgdi32 -luser32
$Z c++ $F -DMETER_TEST -shared -o build/meter_test.dll src/meter.cpp $O -lgdi32 -luser32
$Z c++ $F -municode -o build/host.exe test/host.cpp -lgdi32 -luser32
$Z c++ $F -o build/unit.exe test/unit.cpp
$Z c++ $F -o build/classes.exe test/classes.cpp
$Z c++ $F -o build/replay.exe test/replay.cpp
rm -rf dist; mkdir -p dist; cp build/dinput8.dll LICENSE third_party/MinHook-LICENSE.txt README.md dist/
(cd dist && "${PY:-python3}" -m zipfile -c farever-meter.zip dinput8.dll LICENSE MinHook-LICENSE.txt README.md)
