#!/bin/bash
# <wtl> project: legion-hackintosh | file: build.sh | author: watchthelight </wtl>
# Builds out/LegionHybrid.kext (one translation unit, the 15.5 SDK as for the other Legion kexts).
set -euo pipefail
R=$(cd "$(dirname "$0")" && pwd)
SDK=${SDKROOT:-/Library/Developer/CommandLineTools/SDKs/MacOSX15.5.sdk}
K="$SDK/System/Library/Frameworks/Kernel.framework/Headers"
B="$R/out/LegionHybrid.kext/Contents"
mkdir -p "$B/MacOS" "$R/out/obj"
xcrun clang++ -arch x86_64 -mmacosx-version-min=11.0 -fapple-kext -mkernel -nostdinc -isysroot "$SDK" -I"$K" \
  -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT -std=c++17 -fno-rtti -fno-exceptions -fno-builtin \
  -fno-common -O2 -Wall -Werror -Wno-unused-parameter -Wno-deprecated-declarations -Wno-inconsistent-missing-override \
  -Wno-overloaded-virtual -g0 -c "$R/kext/legionhybrid.cpp" -o "$R/out/obj/legionhybrid.o"
xcrun clang++ -arch x86_64 -mmacosx-version-min=11.0 -fapple-kext -nostdlib -Xlinker -kext -lkmodc++ -lkmod -lcc_kext \
  "$R/out/obj/legionhybrid.o" -o "$B/MacOS/LegionHybrid"
cp "$R/kext/Info.plist" "$B/Info.plist"
codesign -s - -f "$R/out/LegionHybrid.kext" >/dev/null 2>&1 || true
echo "LegionHybrid $(stat -f %z "$B/MacOS/LegionHybrid") B"
# the link check is optional: it lives in the WTLKcAbi repo, so a missing helper must not fail a good build
if [ -f ~/src/kcabi/linkcheck.py ]; then
    python3 ~/src/kcabi/linkcheck.py "$R/out/LegionHybrid.kext" | tail -4
else
    echo "link check skipped: ~/src/kcabi/linkcheck.py not found (see the WTLKcAbi repo)"
fi
