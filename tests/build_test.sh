#!/bin/bash
# <wtl> project: legion-hackintosh | file: tests/build_test.sh | author: watchthelight </wtl>
# Runs build.sh with fake xcrun, stat and codesign (no Mac needed) and checks its exit status: a good build must exit
# 0 even when the optional link check helper is absent, and a failing helper must still fail the build.
# Writes only to ../out/tests/build/.
set -u
cd "$(dirname "$0")"
SRC=$PWD/..
W=$(mkdir -p ../out/tests/build && cd ../out/tests/build && pwd)
mkdir -p "$W/bin" "$W/repo/kext" "$W/home/src/kcabi" "$W/empty"
cat >"$W/bin/xcrun" <<'EOS'
#!/bin/sh
# fake compiler driver: create the file named after -o
while [ $# -gt 0 ]; do [ "$1" = -o ] && { : >"$2"; exit 0; }; shift; done
exit 1
EOS
printf '#!/bin/sh\necho 1234\n' >"$W/bin/stat"
printf '#!/bin/sh\nexit 0\n' >"$W/bin/codesign"
chmod +x "$W/bin/xcrun" "$W/bin/stat" "$W/bin/codesign"
cp "$SRC/build.sh" "$W/repo/build.sh"; cp "$SRC/kext/Info.plist" "$SRC/kext/legionhybrid.cpp" "$W/repo/kext/"
bad=0
check() { if [ "$2" = 0 ]; then echo "ok   $1"; else echo "FAIL $1"; bad=1; fi; }
build() { HOME=$1 PATH="$W/bin:$PATH" bash "$W/repo/build.sh" >"$W/out.txt" 2>&1; }

build "$W/empty"; rc=$?
check "build without the link check helper exits 0 (exit $rc)" $rc
check "it says that the link check was skipped" $(grep -qi 'link check' "$W/out.txt" && echo 0 || echo 1)
printf 'import sys\nsys.exit(0)\n' >"$W/home/src/kcabi/linkcheck.py"
build "$W/home"; rc=$?
check "build with a passing link check exits 0 (exit $rc)" $rc
printf 'import sys\nprint("undefined symbol")\nsys.exit(1)\n' >"$W/home/src/kcabi/linkcheck.py"
build "$W/home"; rc=$?
check "build with a failing link check exits non-zero (exit $rc)" $((rc == 0))
exit $bad
