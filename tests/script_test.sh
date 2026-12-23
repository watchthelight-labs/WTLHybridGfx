#!/bin/bash
# <wtl> project: legion-hackintosh | file: tests/script_test.sh | author: watchthelight </wtl>
# Runs tools/legion-hybrid against fake_sysctl.py, which models the kext's log ring and canned ACPI results.
# Checks the guard flags, that the log file gets every line exactly once, and that the result of a command is not
# taken from a watcher line. Writes only to ../out/tests/script/.
set -u
cd "$(dirname "$0")"
HERE=$PWD
mkdir -p ../out/tests/script/bin
T=$(cd ../out/tests/script && pwd)
printf '#!/bin/sh\nexec python3 "%s/fake_sysctl.py" "$@"\n' "$HERE" >"$T/bin/sysctl"
chmod +x "$T/bin/sysctl"
bad=0
check() { if [ "$2" = 0 ]; then echo "ok   $1"; else echo "FAIL $1"; bad=1; fi; }
fresh() { rm -f "$T/state.json" "$T/all.log" "$T/commands.txt" "$T/hybrid.log" "$T/out.txt"; }
# run the script with the fake in front of PATH; extra variables come before the call
hy() { PATH="$T/bin:$PATH" LH_FAKE_STATE="$T" LEGION_HYBRID_LOG="$T/hybrid.log" bash "$HERE/../tools/legion-hybrid" "$@"; }
changed() { grep -qE 'PXP\._(ON|OFF)|^ldis|WEJF|^rescan|MXDS (0x)?[0-9]+[1-9a-f]' "$T/commands.txt" 2>/dev/null; }

# reads need no flags
fresh; hy probe >"$T/out.txt"; rc=$?
check "probe runs without flags" $((rc != 0))
fresh; out=$(hy mux); rc=$?
check "mux reads the panel state: $out" $([ "$out" = "panel on the iGPU (MXDS 1)" ] && echo 0 || echo 1)

# on needs --yes and --i-accept-power-cut, and nothing may reach the kext before both are there
fresh; out=$(hy on 2>&1); rc=$?
check "on without flags is refused (exit 3)" $((rc != 3)); check "on without flags sends no command" $(changed && echo 1 || echo 0)
fresh; out=$(hy on --yes 2>&1); rc=$?
check "on --yes alone is refused (exit 3)" $((rc != 3)); check "on --yes alone sends no state-changing command" $(changed && echo 1 || echo 0)
check "the refusal names the second flag" $(echo "$out" | grep -q -- '--i-accept-power-cut' && echo 0 || echo 1)
fresh; out=$(hy on --i-accept-power-cut 2>&1); rc=$?
check "on with only the power-cut flag is refused (exit 3)" $((rc != 3)); check "on with only the power-cut flag sends no state-changing command" $(changed && echo 1 || echo 0)
fresh; out=$(LH_FAKE_LINK=up LH_FAKE_NV_AFTER=3 hy on --yes --i-accept-power-cut 2>&1); rc=$?
check "on with both flags and a link comes up (exit 0)" $((rc != 0)); check "on with both flags calls PXP._ON" $(grep -q 'PXP._ON' "$T/commands.txt" && echo 0 || echo 1)
fresh; out=$(LH_FAKE_LINK=down hy on --yes --i-accept-power-cut 2>&1); rc=$?
check "on with both flags and no link tries PXP._OFF (exit 5)" $((rc != 5)); check "the fallback is called" $(grep -q 'PXP._OFF' "$T/commands.txt" && echo 0 || echo 1)
fresh; out=$(hy mux-set dgpu 2>&1); rc=$?
check "mux-set still needs --yes" $((rc != 3))
fresh; out=$(LH_FAKE_ARMED=0 hy on --yes --i-accept-power-cut 2>&1); rc=$?
check "on is refused when the kext is not armed" $((rc != 3))

# the log file must get every line the kext logged, once, although the ring drops old bytes meanwhile
fresh; LH_FAKE_RING=4096 LH_FAKE_PROBE_BYTES=1800 LH_FAKE_NV_AFTER=12 LH_FAKE_LINK=up hy on --yes --i-accept-power-cut >/dev/null 2>&1
tail -n +2 "$T/all.log" >"$T/expected.txt"
grep -v '^== ' "$T/hybrid.log" >"$T/got.txt"
check "ring wrapped during the run (the test is meaningful)" $(awk 'END{exit !(NR > 40)}' "$T/all.log" && [ "$(python3 -c "import json;print(json.load(open('$T/state.json'))['base'])")" -gt 0 ] && echo 0 || echo 1)
check "the log file holds every logged line, once" $(cmp -s "$T/expected.txt" "$T/got.txt" && echo 0 || echo 1)
if ! cmp -s "$T/expected.txt" "$T/got.txt"; then echo "  logged $(wc -l <"$T/expected.txt") lines, file has $(wc -l <"$T/got.txt"), duplicates $(sort "$T/got.txt" | uniq -d | wc -l)"; fi

# a log read that fails (the log grew between sysctl's size query and its copy) must not lose or repeat lines
fresh; LH_FAKE_LOGFAIL=2 hy probe >/dev/null 2>&1
tail -n +2 "$T/all.log" >"$T/expected.txt"; grep -v '^== ' "$T/hybrid.log" >"$T/got.txt"
check "a failed log read is retried: the log file holds every line, once" $(cmp -s "$T/expected.txt" "$T/got.txt" && echo 0 || echo 1)
fresh; LH_FAKE_LOGFAIL=3 hy mux >/dev/null 2>&1; LH_FAKE_LOGFAIL=0 hy probe >/dev/null 2>&1
check "a failed read in one call does not make the next call repeat lines" $([ "$(grep -c 'probe (read only)' "$T/hybrid.log")" = 1 ] && echo 0 || echo 1)

# a watcher line after a command must not become its result
fresh; out=$(LH_FAKE_WATCH=1 hy mux)
check "mux with a watcher line after the command: $out" $([ "$out" = "panel on the iGPU (MXDS 1)" ] && echo 0 || echo 1)
exit $bad
