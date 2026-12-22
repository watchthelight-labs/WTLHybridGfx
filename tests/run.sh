#!/bin/bash
# <wtl> project: legion-hackintosh | file: tests/run.sh | author: watchthelight </wtl>
# Host tests. kext_test.cpp builds the real kext source with lhstub.h standing in for the kernel and runs its logic.
# script_test.sh runs tools/legion-hybrid against a fake sysctl, and build_test.sh runs build.sh with fake build tools.
# Needs clang++, bash and python3. Writes only to ../out/tests/. Nothing here touches hardware.
set -euo pipefail
cd "$(dirname "$0")"
OUT=../out/tests
mkdir -p "$OUT"
for h in IOKit/IOLib.h IOKit/IOService.h IOKit/acpi/IOACPIPlatformDevice.h IOKit/pci/IOPCIDevice.h kern/thread_call.h \
         libkern/c++/OSData.h libkern/c++/OSNumber.h libkern/libkern.h mach/kmod.h sys/sysctl.h; do
    mkdir -p "$OUT/stubs/$(dirname "$h")"
    echo '#include "lhstub.h"' >"$OUT/stubs/$h"
done
# _start and _stop are the kext's entry points; renamed so they do not clash with the C runtime
clang++ -std=c++17 -O1 -g -Wall -Wno-unused-parameter -Wno-unused-function -Wno-deprecated-declarations \
  -D_start=lh_start -D_stop=lh_stop -fsanitize=undefined -fno-sanitize-recover=undefined \
  -I "$OUT/stubs" -I . kext_test.cpp -o "$OUT/kext_test"
"$OUT/kext_test"
bash script_test.sh
bash docs_test.sh
bash build_test.sh
echo "all host tests passed"
