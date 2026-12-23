#!/bin/bash
# <wtl> project: legion-hackintosh | file: tests/docs_test.sh | author: watchthelight </wtl>
# Static checks that the text still matches what the script and the firmware do. Run from anywhere.
set -u
cd "$(dirname "$0")/.."
bad=0
check() { if [ "$2" = 0 ]; then echo "ok   $1"; else echo "FAIL $1"; bad=1; fi; }
no() { ! grep -qE -e "$2" $3; check "$1" $?; }
yes() { grep -qE -e "$2" $3; check "$1" $?; }
no "README does not promise a working power-off" 'turns the GPU off again' README.md
no "HOW-IT-WORKS does not call the order different from the failed tests" 'order in LegionHybrid is different' docs/HOW-IT-WORKS.md
no "HOW-IT-WORKS does not say 'powers the GPU down again at once'" 'powers the GPU down again at once' docs/HOW-IT-WORKS.md
no "RESEARCH has no unfilled path" 'research repo, N-13' docs/RESEARCH.md
no "README does not say this script cut power every time" 'every time it was tried' README.md
no "README does not say 'in three tries' about the script" 'in three tries' README.md
no "the refusal does not say the script cut power each time" 'has ended in a hard power cut each time' tools/legion-hybrid
no "HOW-IT-WORKS does not call the script the same sequence as N-207" 'same sequence N-207' docs/HOW-IT-WORKS.md
no "the command list does not show on without the second flag" 'on --yes`' README.md
no "HOW-IT-WORKS does not say what the EC write does in Hybrid" 'this changes nothing there' docs/HOW-IT-WORKS.md
yes "README says the script has not been run" 'has not been run' README.md
yes "HOW-IT-WORKS says the script has not been run" 'has not been run' docs/HOW-IT-WORKS.md
yes "README names the second flag" '--i-accept-power-cut' README.md
yes "HOW-IT-WORKS names the second flag" '--i-accept-power-cut' docs/HOW-IT-WORKS.md
yes "README says PXP._ON has no time limit" 'no time limit' README.md
yes "the script requires the flag" 'power_cut_given "\$@"' tools/legion-hybrid
yes "README says to load only one of LegionHybrid and LYLegionHybrid" 'never load both' README.md
yes "README says mux-set writes only MXDS" 'writes only .MXDS' README.md
yes "HOW-IT-WORKS says mux-set writes only MXDS" 'writes only .MXDS' docs/HOW-IT-WORKS.md
yes "the script's own help says mux-set writes only MXDS" 'writes only MXDS' tools/legion-hybrid
exit $bad
