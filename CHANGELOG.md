# Changelog

## Unreleased
- Docs: the README says that `mux-set` writes only `MXDS`, and says what a related project does around that write. It also says that LYLegionHybrid, a larger kext derived from this one, uses the same class name, match category and sysctl names, so the two must never be loaded together. `tests/docs_test.sh` checks both. No change to the kext.
- The root port path was `/PC00@0/RP01@60000`, which cannot be the end of the `acpi-path` the machine reports (`IOACPIPlane:/_SB/PC00/RP01@60000/PXSX@0` for the GPU; an ACPI lookup of the `PC00@0` form said "no such ACPI device"). So `link`, `ldis`, `rescan` and the link watcher found no root port, and the `on` script never saw the link come up. The path is `/PC00/RP01@60000` now, in the kext and in `legion-hybrid`, and the host tests use the strings the machine shows, with a fake `cfg` that refuses a path that is not the end of the root port's. Not run on hardware.
- `tests/run.sh`: host tests for the kext logic, the script, `build.sh` and the safety text.
- `build.sh` exits 0 after a good build when the optional link check helper is not installed, and says that it skipped the check. A failing link check still fails the build.
- `legion-hybrid on` needs a second flag, `--i-accept-power-cut`, on top of `--yes` and `legionhybrid=arm`. The same kind of power-on, done by hand and through SSDT code in earlier tests, ended in a hard power cut each time. The script has not been run on hardware and is similar to the last of those tests, not a repeat: it calls `PXP._ON`, waits 2 s instead of 1 s and does not set Link Disable before the power-off. The README, HOW-IT-WORKS and RESEARCH no longer promise a working power-off fallback or a different order from the failed tests. `PXP._ON` waits for the GPU's vendor id with no limit, so the 2 s wait and the fallback may not be reached. Not run on hardware.
- `legion-hybrid` follows the kernel log by an absolute byte offset (new `debug.legionhybrid_logbase`), keeps it in a file so calls inside pipes and `$(...)` no longer lose it, and `last()` reads the result of its own command. Before, `legion-hybrid.log` could miss lines after the ring wrapped or repeat lines, and a watcher line or the blank last line of `sysctl -n` could be taken for a result. `LEGION_HYBRID_LOG` sets the log file. A log read that fails (the log grew while it was read) is repeated up to five times, and the saved offset never moves back. Not run on hardware.
- New sysctl `debug.legionhybrid_logbase`: bytes dropped from the front of the 8 KiB log ring so far. The log is read under its own lock, and the link watcher no longer waits for a running command to log. Not run on hardware.
- `_stop` no longer calls `thread_call_cancel_wait`, which only the private kernel interface exports and a third-party kext cannot link. It sets a stop flag, cancels, waits until no callback reports that it is running, frees the call (retrying while it is queued) and sleeps 10 ms more for a callback that has just been dequeued. That narrows the race at unload; public calls cannot close it. Not run on hardware.
- `eval` and `dsm` stop with a log line when an argument object cannot be allocated, instead of dereferencing a null pointer.
- A JT function 3 call counts as a read only when its whole argument is 0. Before, any value with bits 0 to 2 clear passed, but the firmware also acts on bits 14 to 18. Not run on hardware.
- `debug.legionhybrid_armed` is read from an int now. It was a one-byte flag read as four bytes, so the value depended on what sat next to it. Not run on hardware.
- The ACPI path given to `cfg` (and used for the root port inside the kext) must now end with the given text. Before, any substring matched, so `cfg PXSX 0x0` worked and a short path for the root port could also match the GPU below it. The kext no longer imports `_strnstr`, which only the private kernel interface exports. Not run on hardware.
- `rescan` is refused unless the boot-arg `legionhybrid=arm` is set, like `ldis`. It enumerates the root port, which publishes the GPU. Not run on hardware.

## 0.2 (2026-10-22)
- `ldis 0|1` (armed only) and absolute-path evaluation of the dGPU power resource (`PXP._ON` / `_OFF` / `_STA`).
- Link watcher: the root port's Link Control and Link Status, logged on every change for five minutes after load.
- `legion-hybrid on` clears Link Disable before `PXP._ON` and falls back to `PXP._OFF` when no link comes up.

## 0.1 (2026-10-22)
- First version: `_DSM` with UUID and buffer arguments, ACPI evaluation, PCI config reads, root port rescan, a read-only probe, and the `legion-hybrid` script.
