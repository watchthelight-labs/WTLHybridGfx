<!-- <wtl> project: legion-hackintosh | file: docs/HOW-IT-WORKS.md | author: watchthelight </wtl> -->
# How LegionHybrid works

## The firmware already knows how

Windows does not carry special knowledge of this laptop. NVIDIA's driver calls a few ACPI methods that Lenovo's BIOS provides, and LegionHybrid calls the same ones. All of them are in the BIOS tables (S2CN26WW, SSDT-21 and SSDT-18):

| Interface | What it is for |
|---|---|
| `_DSM` NVOP `A486D8F8-0BDA-471B-A72B-6042A6B5BEE0` | Optimus: capabilities, dGPU power state, HD audio state |
| `_DSM` JT `CBECA351-067B-4924-9CBD-B46B00B86F34` | GC6, the low-power state that keeps video memory alive: enter, exit, status |
| `_DSM` GPS, NBCI, NVPCF | power limits, backlight, cTGP / Dynamic Boost |
| `\_SB.PC00.RP01.PXP._ON` / `_OFF` | the dGPU's power resource; `_ON` runs `PON_`, `GC6O` and `L23D` (the PCIe link coming back) and waits for the GPU's vendor id |
| `EDP1.MXDS` | the panel mux, one GPIO |

`MXDS` is short. Argument 0 reads the GPIO and returns 1 or 2. Argument 1 sets it, and bit 4 of the argument picks the side. In Discrete mode it reads 2, so 2 means the panel is on the RTX 5070, and `MXDS(0x11)` would move it there, `MXDS(0x01)` to the iGPU.

`legion-hybrid mux-set` writes only `MXDS`. The firmware has a second method next to it, `EDP1.LRST`, which holds the panel in reset through an EC field (`PRWO`; argument 1 clears it, argument 2 sets it, argument 0 reads `PRRO`). That reading comes from a hand decode of SSDT-21, with no disassembler run, and `LRST(0)` was never read on this laptop. KSLengYu's [Legion-Pro-5-macOS-Dynamic-MUX](https://github.com/KSLengYu/Legion-Pro-5-macOS-Dynamic-MUX), which reports switching the panel both ways on a Legion Pro 5 16IAX10, does this: park the source GPU's flips, `LRST(1)`, write `MXDS`, `LRST(2)`, wait, then bring the target GPU's display up and send it a hotplug. Its delays are tuned for its OLED panel. We have not repeated any of it, and it needs display-driver parts that do not exist here yet. So a bare `MXDS` write may leave the panel dark, and `mux-set` is only the GPIO step.

## Why the earlier attempts cut power

In Hybrid mode the dGPU is powered off, but the EC does not hold it detached: N-206 read IGPS 0 and HPFF 0 there. `_ON` takes its normal branch whenever HPFF is not set (or DSMF is 2). The Legion project's attempts (N-203 to N-207) called `_ON` or its steps by hand. The GPU got power, but its PCIe link never came up: the root port's Link Disable bit stayed set and the link never trained. N-207 cleared Link Disable first, waited, and still got no link. A GPU that has power but no link makes this laptop cut its own power after about 12 seconds. In N-207 the firmware's power-off after the failed power-on did not remove power either (PSTA still read 1). `POFF` only drops power when the root port's `GPPR()` check returns 1.

`legion-hybrid on` is similar to N-207, through the kext instead of an SSDT, and has not been run on hardware. It differs from N-207 in three ways: it calls `PXP._ON` where N-207's own method ran the power-on steps itself, it waits up to 2 s where N-207 waited 1 s, and it does not set Link Disable again before the power-off. It has not been shown to work:
1. The EC re-attach request (`WEJF(4,0)`), then check that HPFF reads 0. In Hybrid HPFF already reads 0, and what the write does in that state is not known. The check that follows is what matters.
2. Clear Link Disable on the root port.
3. `PXP._ON`. It has no time limit: it loops until the GPU's vendor id reads 0x10DE. If the link never trains, the call does not return, and steps 4 and the power-off below are not reached.
4. Wait up to 2 s for the data link. If it is not up, call `PXP._OFF`. That is a best effort, not a proven rollback.
5. Rescan the root port, so IOPCIFamily finds the RTX 5070 and NvGfx can attach.

For that reason `on` needs `--yes` and `--i-accept-power-cut`, on top of the boot-arg.

The kext also records when Link Disable gets set after boot. Reading IOPCIFamily (`IOPCIBridge.cpp`) points to it: the bridge save sets Link Disable when the bridge has the sleep link-disable flag. That has not been seen live yet.

## What macOS does with two GPUs

macOS still ships Apple's switching drivers (AppleMuxControl in AppleGraphicsControl) for the dual-GPU MacBook Pros it supports. They look for Apple's `GMUX` device and move the whole desktop from one GPU to the other. Unlike Optimus, they never let one GPU render while the other shows the result. LegionHybrid does not use them, for now. What it builds on instead:
- NvGfx runs the RTX 5070 headless when it has no display. Metal apps can still pick it, and their frames are copied to the GPU that owns WindowServer. That is render offload.
- NvGfx's proxy head (`nvfbigpu=1`, branch hybrid-2.5.3) goes one step further. The RTX 5070 composites the whole desktop, and the Intel GPU only scans the result out of its stolen memory. That gives an accelerated desktop in Hybrid mode without an Intel graphics driver.

## The plan

1. Probe, read-only: the mux in both BIOS modes, `_DSM` capabilities, EC flags, and the Link Disable timeline.
2. `legion-hybrid on`, one guarded boot in Hybrid mode.
3. Render offload through NvGfx's headless mode.
4. An accelerated Hybrid desktop through the proxy head, with IGPUConsoleRange 0.5 bringing the dGPU up at boot.
5. Power the dGPU down when it is idle (GC6, or a full power-off with video memory saved). This needs NvGfx to learn runtime power management, and today the GPU takes about 13 s to start.
6. A live panel switch, the way Advanced Optimus does it. The source GPU holds the frame (panel self-refresh) while `MXDS` flips, then the target retrains the eDP link. This needs an Intel display driver.
