<!-- <wtl> project: legion-hackintosh | file: README.md | author: watchthelight </wtl> -->
# WTLHybridGfx

Renamed from `LegionHybrid` on 2026-10-31; the kext is still `LegionHybrid.kext`. Old links redirect here.

Hybrid graphics for macOS on the Lenovo Legion 5 15IAX10 (Core Ultra 9 275HX with its Arrow Lake iGPU, RTX 5070 Laptop). The goal is what Windows gets from NVIDIA Optimus and Advanced Optimus: the RTX 5070 powered only when it is needed, apps rendering on it while the Intel GPU drives the panel, and the panel switched between the two GPUs.

**Status, 2026-10-22: built, not yet run on hardware.** Version 0.2 gives the primitives and a read-only probe. Turning the dGPU on and switching the panel are written but locked behind a boot-arg until a guarded test boot has shown they are safe.

## What is in here

- `kext/`: LegionHybrid.kext. It loads at boot and does nothing on its own. Commands go in through `sysctl debug.legionhybrid` and results come back in `debug.legionhybrid_log` (an 8 KiB ring; `debug.legionhybrid_logbase` counts the bytes it has dropped):
  - `probe`: read-only. It reads the panel mux state, the support lists and capabilities of NVIDIA's `_DSM` interfaces (Optimus, JT/GC6, GPS, NBCI, PCIe), Lenovo's EC flags and the root port's link state.
  - `eval`, `dsm`, `cfg`, `link`, `nv`: single ACPI or PCI reads.
  - `rescan`, `ldis`, and any `eval`/`dsm` that changes state, only with the boot-arg `legionhybrid=arm`.
  - For the first five minutes after load it also logs every change of the root port's Link Control and Link Status, because something sets Link Disable after boot in Hybrid mode.
- `tools/legion-hybrid`: the sequences, kept in a script so they can change without a new kext. Commands: `probe`, `mux`, `on --yes --i-accept-power-cut`, `mux-set igpu|dgpu --yes` (it writes only `MXDS`, see below). Every step is logged to `/Users/Shared/legion-diag/legion-hybrid.log`.
- `docs/RESEARCH.md`: the full research behind it, with sources and confidence for each claim.
- `docs/HOW-IT-WORKS.md`: the firmware interfaces, the power and mux sequences, and why the earlier attempts cut power.

Two related changes live in the NvGfx fork:
- [`hybrid-2.5.3`](https://github.com/watchthelight-labs/WTLNvidiaGfx/tree/hybrid-2.5.3): the NVRMFB proxy head on NvGfx 2.5.3. The RTX 5070 composites the desktop and the Intel GPU only scans it out.
- [`intel-xe`](https://github.com/watchthelight-labs/WTLNvidiaGfx/tree/intel-xe): IGPUConsoleRange 0.5, which brings the dGPU up at boot with the same sequence when `nvfbigpu=1` is set.

## The mux switch is one write

`mux-set` writes only `MXDS`, the one GPIO that selects which GPU's output reaches the panel. It does not hold the panel in reset around the flip, park the source GPU's flips, or retrain the eDP link on the new side. Whether the panel shows a picture after a bare `MXDS` write on this laptop is not known, and nothing has run it. A project that switches the panel on a related laptop does more around the write; see HOW-IT-WORKS. Treat `mux-set` as a probe of the GPIO, not as a working switch.

## LYLegionHybrid: never load both

[KSLengYu/LYLegionHybrid](https://github.com/KSLengYu/LYLegionHybrid) (BSD-2-Clause) is a larger kext derived from this one (version 0.4.3, about 2,700 lines, against our 0.2). It adds a power bridge for NullMoth 3.x's runtime power management, display hotplug handling and sleep hooks, and its author reports it running on a Legion Pro 5 16IAX10. We have not run it on a 15IAX10. It keeps this kext's class name `LegionHybrid`, its `IOMatchCategory` and its sysctl names (`debug.legionhybrid`, `debug.legionhybrid_log`, `debug.legionhybrid_armed`), but has another bundle id (`com.kslengyu.LegionHybrid`, ours is `org.watchthelight.LegionHybrid`). Both can therefore be in the `Kernel > Add` list at once, and the second one to load would define the same class and register the same sysctls. What the kernel does then is not defined, so never load both. Pick one. This kext is the read-only probe and the armed commands; it is not a superset of the other.

## Build

```
./build.sh                         # out/LegionHybrid.kext, link-checked against the running Tahoe kernel collection
```

It needs the Command Line Tools with the macOS 15.5 SDK (as for the other Legion kexts). Inject the kext with OpenCore (Kernel > Add) and copy `tools/legion-hybrid` to `/usr/local/bin`.

## Tests

`tests/run.sh` runs on a Linux or macOS host with clang++, bash and python3, no Mac kernel needed. It builds the kext source against stand-in headers and runs its logic, runs `legion-hybrid` against a fake `sysctl`, runs `build.sh` with fake tools, and checks the safety text. It does not touch hardware.

## Safety

`legion-hybrid on` has not been run on hardware, and nothing shows yet that it is safe. The same kind of power-on, done by hand and through SSDT code in earlier tests, gave the RTX 5070 power but never brought the PCIe link up, and the laptop cut its own power each time. In the last of those tests Link Disable was cleared first. The script is similar to that last test, not a repeat of it: it calls the firmware's `PXP._ON` where the test ran the steps itself, it waits 2 s where the test waited 1 s, and it does not set Link Disable before the power-off. A GPU that has power but no link makes the laptop cut its own power within seconds. That can corrupt disks.

What `on` does:
- refuses unless the panel is on the iGPU and the EC flag HPFF reads 0;
- clears Link Disable, then calls the firmware's own power-on (`PXP._ON`);
- waits two seconds for the link, and then calls the firmware's power-off (`PXP._OFF`) if no link came up.

The last step is not a proven rollback. In an earlier test the firmware's power-off left the GPU powered: its AML only removes power when its `GPPR()` check returns 1. Also, `PXP._ON` waits for the GPU's vendor id with no time limit. If the link never trains, that call may never return, and the two-second wait and the power-off are not reached.

So `on` needs three things: the boot-arg `legionhybrid=arm`, `--yes` and `--i-accept-power-cut`. Back up first, and run it only on a machine you can power-cycle.

## Other machines

The `_DSM` GUIDs and the GC6 and MXDS conventions come from NVIDIA and are common across Optimus laptops. The paths (`RP01`, `PXSX`, `EDP1`, `EC0`), the EC methods (`WEJF`, `REJF`) and the mux GPIO are this Legion's. Read your own ACPI tables before using any of it.

## Credits

- NVIDIA's open-gpu-kernel-modules headers (`nvop.h`, `jt.h`, `nbci.h`) and coreboot's NVIDIA-written Brya ACPI (`nvjt.asl`, `power.asl`), for the `_DSM` functions and the GC6 sequence.
- [Lenovo Legion Toolkit](https://github.com/BartoszCichecki/LenovoLegionToolkit), for Lenovo's GPU mode and EC notification calls.
- [LenovoLegionLinux](https://github.com/johnfanv2/LenovoLegionLinux) and the Linux `lenovo-wmi-gamezone` documentation.
- Apple's IOPCIFamily and IOGraphics sources, and the Linux `apple-gmux` and `vga_switcheroo` code, for how macOS and Linux switch GPUs.
