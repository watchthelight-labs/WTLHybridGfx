# <wtl> project: legion-hackintosh | file: tests/fake_sysctl.py | author: watchthelight </wtl>
# A stand-in for sysctl(8) and the LegionHybrid kext behind it, for script_test.sh. It keeps the same 8 KiB log ring as
# the kext (oldest bytes dropped when full, debug.legionhybrid_logbase counts them) and answers the commands the
# legion-hybrid script sends with canned results. State lives in the folder named by LH_FAKE_STATE.
#   LH_FAKE_ARMED=0|1  LH_FAKE_LINK=up|down  LH_FAKE_WATCH=1 (add a watcher line after every command)
#   LH_FAKE_LOGFAIL=n (the n-th read of debug.legionhybrid_log fails with no output, as sysctl does on ENOMEM)
#   LH_FAKE_PROBE_BYTES=n (size of a probe)  LH_FAKE_NV_AFTER=n (polls of "nv" before the GPU shows)  LH_FAKE_RING=n
import json, os, sys

D = os.environ["LH_FAKE_STATE"]
RING = int(os.environ.get("LH_FAKE_RING", "8192"))
SF = os.path.join(D, "state.json")

def load():
    if os.path.exists(SF):
        return json.load(open(SF))
    return {"log": "", "base": 0, "clock": 1000, "nvpolls": 0, "nv": False, "linkup": False}

def save(s):
    json.dump(s, open(SF, "w"))

def log(s, line):
    s["clock"] += 7
    e = "%d.%03d %s\n" % (s["clock"] // 1000, s["clock"] % 1000, line)
    with open(os.path.join(D, "all.log"), "a") as f:   # everything ever logged, never dropped
        f.write(e)
    if len(s["log"]) + len(e) >= RING:                 # the kext's rule
        drop = min(len(s["log"]) + len(e) - RING + 2048, len(s["log"]))
        s["log"] = s["log"][drop:]
        s["base"] += drop
    s["log"] += e

def command(s, cmd):
    with open(os.path.join(D, "commands.txt"), "a") as f:
        f.write(cmd + "\n")
    t = cmd.split()
    w = t[0] if t else ""
    if w == "probe":
        log(s, "---- probe (read only) ----")
        n = int(os.environ.get("LH_FAKE_PROBE_BYTES", "1800"))
        for i in range(max(1, n // 100)):
            log(s, "/_SB/PC00/RP01@60000/PXSX@0 _DSM CBECA351 f%d a0x0 -> 0x0 buf[4] 01 00 00 00 pad %s" % (i, "x" * 20))
        log(s, "---- probe done ----")
    elif w == "nv":
        s["nvpolls"] += 1
        if s["nv"] and s["nvpolls"] > int(os.environ.get("LH_FAKE_NV_AFTER", "0")):
            log(s, "NVIDIA GPU on PCI: yes")
        else:
            log(s, "NVIDIA GPU on PCI: no")
    elif w == "eval":
        path, name = t[1], t[2]
        res = "0x1" if name == "MXDS" else "0x0"
        log(s, "%s %s(%d) -> 0x0 %s" % (path, name, len(t) - 3, res))
        if name.endswith("PXP._ON") and os.environ.get("LH_FAKE_LINK", "up") == "up":
            s["linkup"] = True
    elif w == "ldis":
        log(s, "RP01 link disable %s: linkctl 0x0040 -> 0x0040" % ("cleared" if t[1] == "0" else "set"))
    elif w == "cfg":
        # like pciByAcpi: the argument has to be the end of the acpi-path the machine reports for the root port
        if not "/_SB/PC00/RP01@60000".endswith(t[1]):
            log(s, "cfg: no IOPCIDevice with acpi-path ending in %s" % t[1])
        else:
            v = "0x2000" if s["linkup"] else "0x1000"
            log(s, "cfg %s +%s/%s = %s" % (t[1], t[2], t[3] if len(t) > 3 else 4, v))
    elif w == "rescan":
        log(s, "RP01 rescan -> 0x0 (link status 0x%x)" % (0x2000 if s["linkup"] else 0x1000))
        s["nv"] = s["linkup"]
    else:
        log(s, "usage: %s" % cmd)
    if os.environ.get("LH_FAKE_WATCH") == "1":
        log(s, "watch RP01 linkctl 0x0040 (LDIS 0) linkstat 0x1000 (DLLA 0)")

def main():
    a = sys.argv[1:]
    s = load()
    if not s["log"]:
        log(s, "LegionHybrid 0.2 loaded, ARMED (state-changing commands allowed)")
    if a[:1] == ["-n"]:
        k = a[1]
        if k == "debug.legionhybrid_armed": print(os.environ.get("LH_FAKE_ARMED", "1"))
        elif k == "debug.legionhybrid_log":
            s["reads"] = s.get("reads", 0) + 1
            save(s)
            if s["reads"] == int(os.environ.get("LH_FAKE_LOGFAIL", "0")): sys.exit(1)
            sys.stdout.write(s["log"] + "\n")
        elif k == "debug.legionhybrid_logbase": print(s["base"])
        else: sys.exit(1)
    elif a and a[0].startswith("debug.legionhybrid="):
        command(s, a[0].split("=", 1)[1])
        save(s)
        return
    else:
        sys.exit(1)
    save(s)

main()
