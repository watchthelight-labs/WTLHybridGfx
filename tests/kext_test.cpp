// <wtl> project: legion-hackintosh | file: tests/kext_test.cpp | author: watchthelight </wtl>
// Host tests for kext/legionhybrid.cpp. The kext source is included as it is; lhstub.h replaces the kernel.
#include "lhstub.h"
#include "../kext/legionhybrid.cpp"

// ---- the fake machine ----
bool gStubFailAlloc;
static std::vector<IOPCIDevice *> gPci;
static std::map<std::string, IOACPIPlatformDevice *> gAcpi;
static std::vector<std::string> gEvals;
static uint64_t gEvalResult;
static std::string gLastAcpiPath;
static bool gRearmOnCancel;
static int gSleeps;
static bool gBootArm;

IORegistryEntry *IORegistryEntry::fromPath(const char *p) {
    const char *pre = "IOACPIPlane:";
    if (strncmp(p, pre, strlen(pre))) return nullptr;
    std::string path = p + strlen(pre);
    auto &d = gAcpi[path];
    if (!d) { d = new IOACPIPlatformDevice; d->path = path; }
    return d;
}
IOReturn IOACPIPlatformDevice::evaluateObject(const char *name, OSObject **res, OSObject **, IOItemCount) {
    gEvals.push_back(path + " " + name);
    if (res) *res = OSNumber::withNumber(gEvalResult, 64);
    return 0;
}
OSIterator *IOService::getMatchingServices(OSDictionary *) {
    OSIterator *it = new OSIterator;
    for (IOPCIDevice *d : gPci) it->list.push_back(d);
    return it;
}
IOLock *IOLockAlloc() { return (IOLock *)calloc(1, sizeof(IOLock)); }
void IOLockLock(IOLock *) {}
void IOLockUnlock(IOLock *) {}
void IOLockFree(IOLock *l) { free(l); }
void IOSleep(unsigned) {
    gSleeps++;
    if (gWatchBusy > 0) gWatchBusy--;	// a running callback finishes meanwhile
}
bool PE_parse_boot_argn(const char *, void *buf, int) { if (!gBootArm) return false; strcpy((char *)buf, "arm"); return true; }
thread_call_t thread_call_allocate(thread_call_func_t f, thread_call_param_t) { auto *c = new stub_thread_call; c->fn = f; return c; }
bool thread_call_enter(thread_call_t c) { bool was = c->pending; c->pending = true; return was; }
bool thread_call_enter_delayed(thread_call_t c, uint64_t) { bool was = c->pending; c->pending = true; return was; }
static bool stubCancel(thread_call_t c) {
    bool was = c->pending; c->pending = false;
    if (gRearmOnCancel) { c->pending = true; gRearmOnCancel = false; }	// a callback that was running re-arms at once
    return was;
}
bool thread_call_cancel(thread_call_t c) { return stubCancel(c); }
bool thread_call_free(thread_call_t c) { if (c->pending) return false; c->freed = true; return true; }	// like xnu: refuses a queued call
void clock_interval_to_deadline(uint32_t, uint32_t, uint64_t *dl) { *dl = 0; }
uint64_t mach_absolute_time() { static uint64_t t = 1000000000ull; return t += 1000000; }
void absolutetime_to_nanoseconds(uint64_t a, uint64_t *n) { *n = a; }
char *strnstr(const char *s, const char *f, size_t n) {
    size_t fl = strlen(f);
    for (size_t i = 0; i + fl <= n && s[i]; i++) if (!strncmp(s + i, f, fl)) return (char *)s + i;
    return nullptr;
}
int sysctl_handle_string(struct sysctl_oid *, void *buf, size_t len, struct sysctl_req *req) {
    if (req->newstr) { strncpy((char *)buf, req->newstr, len - 1); req->newptr = (void *)req->newstr; }
    return 0;
}
void sysctl_register_oid(struct sysctl_oid *o) { o->registered = 1; }
void sysctl_unregister_oid(struct sysctl_oid *o) { o->registered = 0; }

// ---- harness ----
static int gFails, gChecks;
#define CHECK(c, ...) do { gChecks++; if (!(c)) { gFails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static IOPCIDevice *addPci(const char *acpiPath) {
    IOPCIDevice *d = new IOPCIDevice; OSString *s = new OSString; s->s = acpiPath; d->props["acpi-path"] = s;
    gPci.push_back(d); return d;
}
static void resetWorld() {
    gPci.clear(); gEvals.clear(); gEvalResult = 0; gRearmOnCancel = false; gSleeps = 0; gStubFailAlloc = false;
    gLogLen = 0; gLog[0] = 0; gArmed = false;;
    gLogBase = 0;
    gWatchBusy = 0;
}
static void run(const char *cmd) { char b[256]; snprintf(b, sizeof b, "%s", cmd); command(b); }
static bool logHas(const char *s) { return strstr(gLog, s) != nullptr; }

// the end-of-path match: the root port must not be mistaken for the GPU below it. The paths are the ones the real
// machine shows in the acpi-path property (ioreg of the GPU: IOACPIPlane:/_SB/PC00/RP01@60000/PXSX@0, no @0 on PC00).
static void testPciMatch() {
    resetWorld();
    IOPCIDevice *gpu = addPci("IOACPIPlane:/_SB/PC00/RP01@60000/PXSX@0");	// child listed first on purpose
    IOPCIDevice *rp = addPci("IOACPIPlane:/_SB/PC00/RP01@60000");
    IOPCIDevice *other = addPci("IOACPIPlane:/_SB/PC00/RP02@10000");
    IOPCIDevice *f = pciByAcpi(kRP01);
    CHECK(f == rp, "root port path matched %s", f == gpu ? "the GPU below it" : f ? "another device" : "nothing");
    f = pciByAcpi("/PC00/RP01@60000/PXSX@0");
    CHECK(f == gpu, "the full GPU path finds the GPU");
    f = pciByAcpi("/PC00/RP02@10000");
    CHECK(f == other, "an unrelated port is found");
    f = pciByAcpi("/PC00/RP03@20000");
    CHECK(f == nullptr, "a path nobody has finds nothing");
    gPci.clear(); gPci.push_back(rp);
    CHECK(pciByAcpi(kRP01) == rp, "the root port alone is found");
    gPci.clear(); gPci.push_back(gpu);
    CHECK(pciByAcpi(kRP01) == nullptr, "the GPU alone must not answer for the root port");
}

// rescan changes state, so it needs the arm boot-arg like ldis does
static void testRescanGate() {
    resetWorld();
    IOPCIDevice *rp = addPci("IOACPIPlane:/_SB/PC00/RP01@60000");
    run("rescan");
    CHECK(rp->probes == 0, "rescan ran while not armed (%d probes)", rp->probes);
    CHECK(logHas("refused"), "no refusal in the log");
    run("ldis 0");
    CHECK(logHas("ldis changes the root port"), "ldis not refused while not armed");
    int before = rp->probes;
    gArmed = true;
    run("rescan");
    CHECK(rp->probes == before + 1, "armed rescan did not run (%d probes)", rp->probes - before);
    // reads stay open without arming
    gArmed = false; gLogLen = 0; gLog[0] = 0;
    run("link"); run("nv");
    CHECK(!logHas("refused"), "a read command was refused");
}

// the armed flag is read by sysctl as an int, so it has to be one
static void testArmedType() {
    CHECK(sizeof(gArmed) == sizeof(int), "gArmed is %zu byte(s) but the sysctl reads an int", sizeof(gArmed));
    resetWorld(); gBootArm = true;
    _start(nullptr, nullptr);
    CHECK(gArmed == 1, "legionhybrid=arm did not arm");
    CHECK(sysctl__debug_legionhybrid_armed.ptr == (void *)&gArmed, "the armed sysctl points elsewhere");
    gBootArm = false;
    _start(nullptr, nullptr);
    CHECK(gArmed == 0, "armed without the boot-arg");
}

// JT function 3 only reads when its whole argument is zero; the firmware acts on bits 14 to 18 too
static void testReadOnlyDsm() {
    CHECK(readOnlyDsm(kNVOP, 0, 0), "support list of any _DSM is a read");
    CHECK(readOnlyDsm(kJT, 1, 0), "JT caps is a read");
    CHECK(readOnlyDsm(kJT, 3, 0), "JT power control with argument 0 is a read");
    CHECK(!readOnlyDsm(kJT, 3, 1), "JT func 3 arg 1 treated as a read");
    CHECK(!readOnlyDsm(kJT, 3, 0x4000), "JT func 3 with bit 14 (DFGC) treated as a read");
    CHECK(!readOnlyDsm(kJT, 3, 0x10000), "JT func 3 with bit 16 (GPCX) treated as a read");
    CHECK(!readOnlyDsm(kJT, 3, 0xffff0000u), "JT func 3 with high bits treated as a read");
    CHECK(!readOnlyDsm(kNVOP, 1, 0), "NVOP func 1 treated as a read");
}

// a failed allocation must be refused, not dereferenced
static void testAllocFailure() {
    resetWorld();
    gStubFailAlloc = true;
    run("eval /_SB/PC00/LPCB@1f0000/EC0 REJF 2");
    run("dsm /_SB/PC00/RP01@60000/PXSX@0 CBECA351-067B-4924-9CBD-B46B00B86F34 0x103 0 0");
    gStubFailAlloc = false;
    CHECK(gEvals.empty(), "an ACPI call went out with a missing argument");
    run("eval /_SB/PC00/LPCB@1f0000/EC0 REJF 2");
    CHECK(gEvals.size() == 1, "the good call did not run");
}

// the watcher: stop must end with the call freed and no re-arm left behind, using only public thread_call calls
static void testStop() {
    resetWorld(); gBootArm = false;
    _start(nullptr, nullptr);
    thread_call_t c = gWatch;
    CHECK(c && c->pending, "the watcher was not started");
    gRearmOnCancel = true;	// a callback in flight re-arms right after the first cancel
    _stop(nullptr, nullptr);
    CHECK(c->freed, "the watcher call was not freed");
    CHECK(!c->pending, "a pending call was left behind");
    // a callback that is still running: stop waits for it before it frees the call
    resetWorld(); gBootArm = false;
    _start(nullptr, nullptr);
    c = gWatch;
    gWatchBusy = 3;
    _stop(nullptr, nullptr);
    CHECK(c->freed && !c->pending, "the watcher was not freed with a running callback");
    CHECK(gSleeps >= 3, "stop did not wait for the running callback (%d sleeps)", gSleeps);
    // a callback that thread_call has dequeued but that has not raised its busy count yet is invisible to stop:
    // stop must give it a short grace period after the call is freed, even when nothing looked busy
    resetWorld(); gBootArm = false; gSleeps = 0;
    _start(nullptr, nullptr);
    c = gWatch;
    _stop(nullptr, nullptr);
    CHECK(c->freed && gSleeps >= 1, "stop left no grace period after freeing an idle watcher (%d sleeps)", gSleeps);
}

// the log: a reader that remembers how many bytes it has seen must get every byte or be told how many it lost
static std::string readHandler(int (*h)(struct sysctl_oid *, void *, int, struct sysctl_req *)) {
    struct sysctl_req rq; h(nullptr, nullptr, 0, &rq); return rq.out;
}
static uint64_t logBaseForTest() { struct sysctl_req rq; uint64_t v = 0; lh_logbase_sysctl(nullptr, nullptr, 0, &rq); memcpy(&v, rq.out.data(), sizeof v); return v; }
static void testLogWrap() {
    resetWorld();
    std::string expect;	// everything ever logged
    std::string got;	// what the reader assembled
    uint64_t seen = 0, lost = 0, total = 0;
    for (int round = 0; round < 40; round++) {
        for (int k = 0; k < 7; k++) {
            lhLog("line %d.%d %s", round, k, "0123456789012345678901234567890123456789012345678901234567890123");
            std::string last(gLog); size_t nl = last.rfind('\n', last.size() - 2);
            expect += last.substr(nl == std::string::npos ? 0 : nl + 1);
        }
        std::string text = readHandler(lh_log_sysctl);
        if (!text.empty() && text.back() == 0) text.pop_back();
        uint64_t base = logBaseForTest();
        total = base + text.size();
        if (seen < base) { lost += base - seen; seen = base; }
        size_t off = (size_t)(seen - base);
        if (off > text.size()) off = text.size();
        got += text.substr(off);
        seen = total;
    }
    CHECK(total == expect.size(), "byte count %llu, logged %zu", (unsigned long long)total, expect.size());
    CHECK(got.size() + lost == expect.size(), "reader got %zu and lost %llu, logged %zu", got.size(), (unsigned long long)lost, expect.size());
    CHECK(expect.size() > sizeof gLog, "the test never wrapped the ring");
    CHECK(lost == 0, "reader lost %llu bytes although it read after every 7 lines", (unsigned long long)lost);
    CHECK(got == expect, "reader text differs from what was logged");
    CHECK(strlen(gLog) == gLogLen, "log is not NUL terminated at its length");
    // one very large burst: the loss is reported, not hidden
    uint64_t seen2 = total;
    for (int k = 0; k < 150; k++) lhLog("burst %d %s", k, "01234567890123456789012345678901234567890123456789012345678901234567890123456789");
    std::string text = readHandler(lh_log_sysctl); if (!text.empty() && text.back() == 0) text.pop_back();
    uint64_t base = logBaseForTest();
    CHECK(base > seen2, "the burst did not push the reader past the ring");
    CHECK(base + text.size() > seen2, "the end of the log moved back");
}

int main(int argc, char **argv) {
    struct { const char *name; void (*fn)(); } tests[] = {
        { "pci", testPciMatch },
        { "rescan", testRescanGate },
        { "armed", testArmedType },
        { "dsm", testReadOnlyDsm },
        { "alloc", testAllocFailure },
        { "stop", testStop },
        { "log", testLogWrap },
    };
    for (auto &t : tests)
        if (argc < 2 || !strcmp(argv[1], t.name)) { t.fn(); }
    printf("%d checks, %d failed\n", gChecks, gFails);
    return gFails ? 1 : 0;
}
