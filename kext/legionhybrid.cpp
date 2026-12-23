// LegionHybrid: the ACPI and PCI primitives for hybrid graphics on the Lenovo Legion 5 15IAX10 (Arrow Lake iGPU +
// RTX 5070 Laptop): NVIDIA's _DSM interfaces (NVOP, JT/GC6, GPS, NBCI, NVPCF, PEX), the MXDS display mux, the EC flags,
// PCI config reads and a root-port rescan. Commands go in through sysctl debug.legionhybrid, results come back through
// debug.legionhybrid_log. Anything that can change state is refused unless the boot-arg legionhybrid=arm is set; the
// power and mux sequences themselves live in the legion-hybrid script, so they can change without a new kext.
// <wtl> project: legion-hackintosh | author: watchthelight </wtl>

#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/acpi/IOACPIPlatformDevice.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <kern/thread_call.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <string.h>
#include <sys/sysctl.h>
#include <stdarg.h>

static void lhRegister(); static void lhUnregister();
extern "C" kern_return_t _start(kmod_info_t *ki, void *d); extern "C" kern_return_t _stop(kmod_info_t *ki, void *d);
extern "C" { KMOD_EXPLICIT_DECL(org.watchthelight.LegionHybrid, "0.2", _start, _stop) }

// gLog is a ring: when it is full the oldest bytes go. gLogBase counts every byte dropped so far, so a reader that
// remembers an absolute offset (bytes written since load) can tell what it missed. gLogLock guards both; gLock only
// serialises commands and can be held for a long time by an ACPI call, so the log must not wait for it.
static char gLog[8192]; static size_t gLogLen; static uint64_t gLogBase; static IOLock *gLogLock;
static IOLock *gLock; static int gArmed;	// int, because sysctl reads it as one

static void lhLog(const char *fmt, ...) __printflike(1, 2);
static void lhLog(const char *fmt, ...)
{
    char line[320]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    uint64_t ms; absolutetime_to_nanoseconds(mach_absolute_time(), &ms); ms /= 1000000;
    char e[360]; int n = snprintf(e, sizeof e, "%llu.%03llu %s\n", ms / 1000, ms % 1000, line);
    if (n <= 0) return;
    size_t k = (size_t)n < sizeof e ? (size_t)n : sizeof e - 1;
    IOLockLock(gLogLock);
    if (gLogLen + k >= sizeof gLog) {
        size_t drop = gLogLen + k - sizeof gLog + 2048; if (drop > gLogLen) drop = gLogLen;
        memmove(gLog, gLog + drop, gLogLen - drop); gLogLen -= drop; gLogBase += drop;
    }
    memcpy(gLog + gLogLen, e, k); gLogLen += k; gLog[gLogLen] = 0;
    IOLockUnlock(gLogLock);
}

// ---- ACPI ----

static IOACPIPlatformDevice *acpiDev(const char *path)
{
    char p[200]; snprintf(p, sizeof p, "IOACPIPlane:%s", path);
    return OSDynamicCast(IOACPIPlatformDevice, IORegistryEntry::fromPath(p));
}

static void fmtResult(OSObject *res, char *rv, size_t len)
{
    if (OSNumber *n = OSDynamicCast(OSNumber, res)) { snprintf(rv, len, "0x%llx", n->unsigned64BitValue()); return; }
    if (OSString *s = OSDynamicCast(OSString, res)) { snprintf(rv, len, "\"%s\"", s->getCStringNoCopy()); return; }
    if (OSData *d = OSDynamicCast(OSData, res)) {
        int o = snprintf(rv, len, "buf[%u]", d->getLength());
        const uint8_t *b = (const uint8_t *)d->getBytesNoCopy();
        for (unsigned i = 0; b && i < d->getLength() && i < 32 && o < (int)len - 4; i++) o += snprintf(rv + o, len - (size_t)o, " %02x", b[i]);
        return;
    }
    snprintf(rv, len, "%s", res ? res->getMetaClass()->getClassName() : "none");
}

static IOReturn evalLog(const char *path, const char *name, OSObject **args, IOItemCount na, uint64_t *out = nullptr)
{
    IOACPIPlatformDevice *dev = acpiDev(path);
    if (!dev) { lhLog("%s: no such ACPI device", path); return kIOReturnNotFound; }
    OSObject *res = nullptr;
    IOReturn r = dev->evaluateObject(name, &res, na ? args : nullptr, na);
    char rv[160]; fmtResult(res, rv, sizeof rv);
    lhLog("%s %s(%u) -> 0x%x %s", path, name, (unsigned)na, (unsigned)r, rv);
    if (out) {
        if (OSNumber *n = OSDynamicCast(OSNumber, res)) *out = n->unsigned64BitValue();
        else if (OSData *d = OSDynamicCast(OSData, res); d && d->getLength() >= 4) *out = *(const uint32_t *)d->getBytesNoCopy();
    }
    OSSafeReleaseNULL(res);
    dev->release();
    return r;
}

// "A486D8F8-0BDA-471B-A72B-6042A6B5BEE0" -> the ToUUID byte order ACPI _DSM expects
static bool parseUuid(const char *s, uint8_t out[16])
{
    uint8_t b[16]; int n = 0;
    for (const char *p = s; *p && n < 32; p++) {
        if (*p == '-') continue;
        int v = (*p >= '0' && *p <= '9') ? *p - '0' : (*p >= 'a' && *p <= 'f') ? *p - 'a' + 10 : (*p >= 'A' && *p <= 'F') ? *p - 'A' + 10 : -1;
        if (v < 0) return false;
        if (n % 2 == 0) b[n / 2] = (uint8_t)(v << 4); else b[n / 2] |= (uint8_t)v;
        n++;
    }
    if (n != 32) return false;
    static const int order[16] = { 3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15 };
    for (int i = 0; i < 16; i++) out[i] = b[order[i]];
    return true;
}

// _DSM(uuid, rev, func, Arg3): NVIDIA's interfaces take Arg3 as a 4-byte buffer
static IOReturn dsm(const char *path, const char *uuid, uint32_t rev, uint32_t func, uint32_t arg, uint64_t *out = nullptr)
{
    uint8_t u[16];
    if (!parseUuid(uuid, u)) { lhLog("bad uuid %s", uuid); return kIOReturnBadArgument; }
    OSObject *args[4] = { OSData::withBytes(u, 16), OSNumber::withNumber(rev, 32), OSNumber::withNumber(func, 32),
                          OSData::withBytes(&arg, 4) };
    char name[48]; snprintf(name, sizeof name, "_DSM %.8s f%u a0x%x", uuid, func, arg);
    IOACPIPlatformDevice *dev = acpiDev(path);
    IOReturn r = kIOReturnNotFound;
    if (!args[0] || !args[1] || !args[2] || !args[3]) {
        lhLog("%s: out of memory for the _DSM arguments", path); r = kIOReturnNoMemory;
        if (dev) dev->release();
    } else if (dev) {
        OSObject *res = nullptr;
        r = dev->evaluateObject("_DSM", &res, args, 4);
        char rv[160]; fmtResult(res, rv, sizeof rv);
        lhLog("%s %s -> 0x%x %s", path, name, (unsigned)r, rv);
        if (out) {
            if (OSNumber *n = OSDynamicCast(OSNumber, res)) *out = n->unsigned64BitValue();
            else if (OSData *d = OSDynamicCast(OSData, res); d && d->getLength() >= 4) *out = *(const uint32_t *)d->getBytesNoCopy();
        }
        OSSafeReleaseNULL(res);
        dev->release();
    } else lhLog("%s: no such ACPI device", path);
    for (auto *a : args) OSSafeReleaseNULL(a);
    return r;
}

// ---- PCI ----

// the path has to END with the suffix: the root port's path is also the start of its child's path (the GPU)
static bool pathEndsWith(const char *path, const char *suffix)
{
    size_t n = strlen(path), k = strlen(suffix);
    return k > 0 && k <= n && !strcmp(path + n - k, suffix);
}

static IOPCIDevice *pciByAcpi(const char *suffix)
{
    IOPCIDevice *found = nullptr;
    if (OSDictionary *m = IOService::serviceMatching("IOPCIDevice")) {
        if (OSIterator *it = IOService::getMatchingServices(m)) {
            while (OSObject *o = it->getNextObject()) {
                IOPCIDevice *d = OSDynamicCast(IOPCIDevice, o);
                OSString *ap = d ? OSDynamicCast(OSString, d->getProperty("acpi-path")) : nullptr;
                if (ap && pathEndsWith(ap->getCStringNoCopy(), suffix)) { found = d; found->retain(); break; }
            }
            it->release();
        }
        m->release();
    }
    return found;
}

static bool nvidiaPresent()
{
    bool nv = false;
    if (OSDictionary *m = IOService::serviceMatching("IOPCIDevice")) {
        if (OSIterator *it = IOService::getMatchingServices(m)) {
            while (OSObject *o = it->getNextObject())
                if (IOPCIDevice *d = OSDynamicCast(IOPCIDevice, o))
                    if (d->configRead16(kIOPCIConfigVendorID) == 0x10de && d->configRead8(kIOPCIConfigClassCode + 2) == 0x03) { nv = true; break; }
            it->release();
        }
        m->release();
    }
    return nv;
}

// the end of the acpi-path property of the root port: the GPU below it reads IOACPIPlane:/_SB/PC00/RP01@60000/PXSX@0
static const char *const kRP01 = "/PC00/RP01@60000";

// root port link: Link Control 0x50 (bit 4 Link Disable), Link Status 0x52 (bit 13 data link active), slot status
static void rp01Link()
{
    IOPCIDevice *rp = pciByAcpi(kRP01);
    if (!rp) { lhLog("RP01: no IOPCIDevice"); return; }
    lhLog("RP01 cmd 0x%04x linkctl 0x%04x linkstat 0x%04x slotstat 0x%04x devctl2 0x%04x secbus %u",
          rp->configRead16(0x04), rp->configRead16(0x50), rp->configRead16(0x52), rp->configRead16(0x5a),
          rp->configRead16(0x68), rp->configRead8(0x19));
    rp->release();
}

// Link Disable (Link Control bit 4) on RP01, the one write the power-on sequence needs before PXP._ON can retrain
static void setLdis(bool on)
{
    IOPCIDevice *rp = pciByAcpi(kRP01);
    if (!rp) { lhLog("RP01: no IOPCIDevice"); return; }
    uint16_t lc = rp->configRead16(0x50);
    rp->configWrite16(0x50, on ? (uint16_t)(lc | 0x10) : (uint16_t)(lc & ~0x10));
    lhLog("RP01 link disable %s: linkctl 0x%04x -> 0x%04x", on ? "set" : "cleared", lc, rp->configRead16(0x50));
    rp->release();
}

// N-207 found Link Disable set some time after boot; this records when, so the culprit can be named
static thread_call_t gWatch;
static void watchStep();
static int gWatchLeft;
static volatile int gWatchStop, gWatchBusy;	// _stop sets the first; the callback holds the second while it runs
static uint32_t gWatchLast = 0xffffffff;
static void watchFire(thread_call_param_t, thread_call_param_t)
{
    __atomic_add_fetch(&gWatchBusy, 1, __ATOMIC_SEQ_CST);
    if (!__atomic_load_n(&gWatchStop, __ATOMIC_SEQ_CST)) watchStep();
    __atomic_sub_fetch(&gWatchBusy, 1, __ATOMIC_SEQ_CST);
}
static void watchStep()
{
    if (IOPCIDevice *rp = pciByAcpi(kRP01)) {
        uint32_t v = (uint32_t)rp->configRead16(0x50) | ((uint32_t)rp->configRead16(0x52) << 16);
        if (v != gWatchLast) {
            lhLog("watch RP01 linkctl 0x%04x (LDIS %u) linkstat 0x%04x (DLLA %u)", v & 0xffff, (v >> 4) & 1, v >> 16, (v >> 29) & 1);
            gWatchLast = v;
        }
        rp->release();
    }
    if (--gWatchLeft > 0 && !__atomic_load_n(&gWatchStop, __ATOMIC_SEQ_CST)) {
        uint64_t dl; clock_interval_to_deadline(500, kMillisecondScale, &dl);
        thread_call_enter_delayed(gWatch, dl);
    }
}

static IOReturn rescanRp01()
{
    IOPCIDevice *rp = pciByAcpi(kRP01);
    if (!rp) { lhLog("RP01: no IOPCIDevice"); return kIOReturnNotFound; }
    IOReturn r = rp->requestProbe(kIOPCIProbeOptionNeedsScan | kIOPCIProbeOptionDone);
    lhLog("RP01 rescan -> 0x%x (link status 0x%x)", (unsigned)r, (unsigned)rp->configRead16(0x52));
    rp->release();
    return r;
}

// ---- the read-only probe ----

static const char *const kPXSX = "/_SB/PC00/RP01@60000/PXSX@0";
static const char *const kEDP1 = "/_SB/PC00/RP01@60000/PXSX@0/EDP1@8000a450";
static const char *const kRP01A = "/_SB/PC00/RP01@60000";
static const char *const kEC0 = "/_SB/PC00/LPCB@1f0000/EC0";
static const char *const kNVOP = "A486D8F8-0BDA-471B-A72B-6042A6B5BEE0";
static const char *const kJT = "CBECA351-067B-4924-9CBD-B46B00B86F34";
static const char *const kGPS = "A3132D01-8CDA-49BA-A52E-BC9D46DF6B81";
static const char *const kNBCI = "D4A50B75-65C7-46F7-BFB7-41514CEA0244";
static const char *const kPEX = "E5C937D0-3553-4D7A-9117-EA4D19C3434D";

static void probeAll()
{
    lhLog("---- probe (read only) ----");
    OSObject *a0[1] = { OSNumber::withNumber(0ull, 32) };
    evalLog(kEDP1, "MXDS", a0, 1);	// 1 iGPU, 2 dGPU (2 measured in Discrete)
    evalLog(kEDP1, "MXDM", a0, 1);	// returns DSMF
    evalLog(kEDP1, "MXID", a0, 1);
    OSSafeReleaseNULL(a0[0]);
    dsm(kPXSX, kNVOP, 0x100, 0, 0);	// supported functions
    dsm(kPXSX, kJT, 0x103, 0, 0);
    dsm(kPXSX, kJT, 0x103, 1, 0);	// JT CAPS
    dsm(kPXSX, kJT, 0x103, 3, 0);	// POWERCONTROL, GPC 0 = get status only
    dsm(kPXSX, kGPS, 0x200, 0, 0);
    dsm(kPXSX, kNBCI, 0x102, 0, 0);
    dsm(kRP01A, kPEX, 4, 0, 0);
    static const uint32_t kRejf[] = { 1, 2 };	// Lenovo EC: REJF 1 = IGPS, 2 = HPFF (N-206)
    for (uint32_t f : kRejf) {
        OSObject *a[1] = { OSNumber::withNumber(f, 32) };
        evalLog(kEC0, "REJF", a, 1);
        OSSafeReleaseNULL(a[0]);
    }
    evalLog(kPXSX, "\\DSMF", nullptr, 0);
    evalLog(kRP01A, "LDIS", nullptr, 0);
    evalLog(kRP01A, "PSTA", nullptr, 0);
    evalLog(kPXSX, "_STA", nullptr, 0);
    evalLog(kPXSX, "\\_SB.PC00.RP01.PXP._STA", nullptr, 0);
    rp01Link();
    lhLog("NVIDIA GPU on PCI: %s", nvidiaPresent() ? "yes" : "no");
    lhLog("---- probe done ----");
}

// read-only evaluations allowed without arming: (name, required single argument or -1 for none)
static bool readOnly(const char *name, IOItemCount na, uint64_t a0)
{
    static const char *const free_[] = { "MXID", "_STA", "_ADR", "\\DSMF", "LDIS", "PSTA", "REJF", "GGOV",
                                         "\\_SB.PC00.RP01.PXP._STA" };
    if ((!strcmp(name, "MXDS") || !strcmp(name, "MXDM")) && na == 1 && a0 == 0) return true;
    for (const char *f : free_) if (!strcmp(name, f)) return true;
    return false;
}

static bool readOnlyDsm(const char *uuid, uint32_t func, uint32_t arg)
{
    if (func == 0) return true;	// the support list of any _DSM
    // JT func 3 reads only with Arg3 == 0: the firmware stores all of Arg3 and acts on bits 14 to 18 (DFGC, GPCX) too
    if (!strcasecmp(uuid, kJT) && (func == 1 || (func == 3 && arg == 0))) return true;
    return false;
}

static void command(char *cmd)
{
    char *tok[12]; int nt = 0;
    for (char *p = cmd; *p && nt < 12; ) {
        while (*p == ' ' || *p == '\n') *p++ = 0;
        if (!*p) break;
        tok[nt++] = p;
        while (*p && *p != ' ' && *p != '\n') p++;
    }
    if (nt == 0) return;
    if (!strcmp(tok[0], "probe")) { probeAll(); return; }
    if (!strcmp(tok[0], "nv")) { lhLog("NVIDIA GPU on PCI: %s", nvidiaPresent() ? "yes" : "no"); return; }
    if (!strcmp(tok[0], "link")) { rp01Link(); return; }
    if (!strcmp(tok[0], "rescan")) {	// a rescan under a powered root port publishes the GPU, so it needs arming
        if (!gArmed) lhLog("refused: rescan enumerates the root port; boot with legionhybrid=arm");
        else rescanRp01();
        return;
    }
    if (!strcmp(tok[0], "ldis") && nt == 2) {
        if (!gArmed) lhLog("refused: ldis changes the root port; boot with legionhybrid=arm");
        else setLdis(tok[1][0] == '1');
        return;
    }
    if (!strcmp(tok[0], "cfg") && nt >= 3) {	// cfg <acpi-path suffix> <offset> [1|2|4]
        IOPCIDevice *d = pciByAcpi(tok[1]);
        if (!d) { lhLog("cfg: no IOPCIDevice with acpi-path ending in %s", tok[1]); return; }
        uint32_t off = (uint32_t)strtoul(tok[2], nullptr, 0), w = nt > 3 ? (uint32_t)strtoul(tok[3], nullptr, 0) : 4;
        uint32_t v = w == 1 ? d->configRead8(off) : w == 2 ? d->configRead16(off) : d->configRead32(off);
        lhLog("cfg %s +0x%x/%u = 0x%x", tok[1], off, w, v);
        d->release();
        return;
    }
    if (!strcmp(tok[0], "eval") && nt >= 3) {	// eval <path> <name> [ints]
        OSObject *args[8] = {}; IOItemCount na = 0;
        for (int i = 3; i < nt && na < 8; i++) args[na++] = OSNumber::withNumber(strtouq(tok[i], nullptr, 0), 64);
        bool have = true;
        for (IOItemCount i = 0; i < na; i++) if (!args[i]) have = false;
        uint64_t a0 = na && have ? OSDynamicCast(OSNumber, args[0])->unsigned64BitValue() : 0;
        if (!have) lhLog("eval: out of memory for the arguments");
        else if (!gArmed && !readOnly(tok[2], na, a0)) lhLog("refused: %s can change state; boot with legionhybrid=arm", tok[2]);
        else evalLog(tok[1], tok[2], args, na);
        for (IOItemCount i = 0; i < na; i++) OSSafeReleaseNULL(args[i]);
        return;
    }
    if (!strcmp(tok[0], "dsm") && nt >= 5) {	// dsm <path> <uuid> <rev> <func> [arg]
        uint32_t rev = (uint32_t)strtoul(tok[3], nullptr, 0), func = (uint32_t)strtoul(tok[4], nullptr, 0);
        uint32_t arg = nt > 5 ? (uint32_t)strtoul(tok[5], nullptr, 0) : 0;
        if (!gArmed && !readOnlyDsm(tok[2], func, arg)) lhLog("refused: _DSM func %u can change state; boot with legionhybrid=arm", func);
        else dsm(tok[1], tok[2], rev, func, arg);
        return;
    }
    lhLog("usage: probe | nv | link | rescan (armed) | ldis 0|1 (armed) | cfg <acpi suffix> <off> [w] | eval <path> <name> [ints] | "
          "dsm <path> <uuid> <rev> <func> [arg]");
}

static int lh_sysctl(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    char cmd[256] = {};
    int err = sysctl_handle_string(nullptr, cmd, sizeof cmd, req);
    if (err || !req->newptr) return err;
    IOLockLock(gLock);	// one command at a time; ACPI evaluation sleeps
    command(cmd);
    IOLockUnlock(gLock);
    return 0;
}
static int lh_log_sysctl(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    IOLockLock(gLogLock);
    int err = SYSCTL_OUT(req, gLog, gLogLen + 1);
    IOLockUnlock(gLogLock);
    return err;
}
// bytes dropped from the front of the log so far: log offset 0 is byte gLogBase of everything ever logged
static int lh_logbase_sysctl(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    IOLockLock(gLogLock);
    uint64_t v = gLogBase;
    IOLockUnlock(gLogLock);
    return SYSCTL_OUT(req, &v, sizeof v);
}
SYSCTL_PROC(_debug, OID_AUTO, legionhybrid, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, lh_sysctl, "A",
            "LegionHybrid command: probe | nv | link | rescan | cfg | eval | dsm");
SYSCTL_PROC(_debug, OID_AUTO, legionhybrid_log, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, lh_log_sysctl, "A",
            "LegionHybrid log");
SYSCTL_PROC(_debug, OID_AUTO, legionhybrid_logbase, CTLTYPE_QUAD | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, lh_logbase_sysctl, "Q",
            "LegionHybrid log: bytes dropped from its front so far");
SYSCTL_INT(_debug, OID_AUTO, legionhybrid_armed, CTLFLAG_RD | CTLFLAG_LOCKED, &gArmed, 0, "1 when state-changing commands are allowed");

static void lhRegister()
{
    sysctl_register_oid(&sysctl__debug_legionhybrid);
    sysctl_register_oid(&sysctl__debug_legionhybrid_log);
    sysctl_register_oid(&sysctl__debug_legionhybrid_logbase);
    sysctl_register_oid(&sysctl__debug_legionhybrid_armed);
}
static void lhUnregister()
{
    sysctl_unregister_oid(&sysctl__debug_legionhybrid);
    sysctl_unregister_oid(&sysctl__debug_legionhybrid_log);
    sysctl_unregister_oid(&sysctl__debug_legionhybrid_logbase);
    sysctl_unregister_oid(&sysctl__debug_legionhybrid_armed);
}

extern "C" kern_return_t _start(kmod_info_t *, void *)
{
    char v[8] = {};
    gLock = IOLockAlloc(); gLogLock = IOLockAlloc();
    if (!gLock || !gLogLock) { if (gLock) IOLockFree(gLock); if (gLogLock) IOLockFree(gLogLock); return KERN_FAILURE; }
    gArmed = PE_parse_boot_argn("legionhybrid", v, sizeof v) && !strncmp(v, "arm", 3);
    lhRegister();
    lhLog("LegionHybrid 0.2 loaded, %s", gArmed ? "ARMED (state-changing commands allowed)" : "read-only");
    gWatchStop = 0;
    if ((gWatch = thread_call_allocate(watchFire, nullptr)) != nullptr) {
        gWatchLeft = 600;	// 5 minutes at 500 ms
        thread_call_enter(gWatch);
    }
    return KERN_SUCCESS;
}
extern "C" kern_return_t _stop(kmod_info_t *, void *)
{
    lhUnregister();
    if (gWatch) {
        // thread_call_cancel_wait is private KPI. In its place: stop the callback from re-arming, cancel, wait until
        // it is not running, and free; thread_call_free refuses while the call is still queued, so try again.
        __atomic_store_n(&gWatchStop, 1, __ATOMIC_SEQ_CST);
        for (;;) {
            thread_call_cancel(gWatch);
            if (__atomic_load_n(&gWatchBusy, __ATOMIC_SEQ_CST) == 0 && thread_call_free(gWatch)) break;
            IOSleep(10);
        }
        gWatch = nullptr;
        // a callback that thread_call has dequeued but that has not raised gWatchBusy yet is not seen above, and
        // thread_call_free does not wait for it. Give it time to finish; this narrows the race, it does not close it.
        IOSleep(10);
    }
    IOLockFree(gLock); IOLockFree(gLogLock);
    return KERN_SUCCESS;
}

// a resident service so IOKit loads the kext at boot (IOResources match); it does nothing on its own
class LegionHybrid : public IOService {
    OSDeclareDefaultStructors(LegionHybrid)
public:
    bool start(IOService *provider) override { if (!IOService::start(provider)) return false; registerService(); return true; }
};
OSDefineMetaClassAndStructors(LegionHybrid, IOService)
