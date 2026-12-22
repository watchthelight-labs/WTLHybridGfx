// <wtl> project: legion-hackintosh | file: tests/lhstub.h | author: watchthelight </wtl>
// Host stand-ins for the few kernel and IOKit calls that kext/legionhybrid.cpp makes, so its logic runs in a plain
// process. They model only what the tests need: a fake PCI and ACPI registry, a thread call that can be pending or
// running, and sysctl handlers that can be called directly. Nothing here is the real kernel.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <string>
#include <vector>
#include <map>

typedef int kern_return_t;
typedef int IOReturn;
typedef uint32_t IOItemCount;
#define KERN_SUCCESS 0
#define KERN_FAILURE 5
#define kIOReturnNotFound ((IOReturn)0xe00002f0)
#define kIOReturnBadArgument ((IOReturn)0xe00002c2)
#define kIOReturnNoMemory ((IOReturn)0xe00002bd)
#define __printflike(a, b) __attribute__((format(printf, a, b)))
#define KMOD_EXPLICIT_DECL(a, b, c, d)
struct kmod_info_t { int unused; };

// ---- libkern objects ----
struct OSMetaClassStub { const char *name; const char *getClassName() const { return name; } };
struct OSObject {
    int rc = 1;
    virtual ~OSObject() {}
    void retain() { rc++; }
    virtual void release() { if (--rc <= 0) delete this; }
    OSMetaClassStub *getMetaClass() { static OSMetaClassStub m = { "OSObject" }; return &m; }
};
#define OSDynamicCast(type, inst) dynamic_cast<type *>(inst)
#define OSSafeReleaseNULL(p) do { if (p) (p)->release(); (p) = nullptr; } while (0)
#define OSDeclareDefaultStructors(c)
#define OSDefineMetaClassAndStructors(c, s)
extern bool gStubFailAlloc;
struct OSNumber : OSObject {
    uint64_t v;
    static OSNumber *withNumber(uint64_t x, int) { if (gStubFailAlloc) return nullptr; OSNumber *n = new OSNumber; n->v = x; return n; }
    uint64_t unsigned64BitValue() const { return v; }
};
struct OSString : OSObject {
    std::string s;
    const char *getCStringNoCopy() const { return s.c_str(); }
    size_t getLength() const { return s.size(); }
};
struct OSData : OSObject {
    std::vector<uint8_t> b;
    static OSData *withBytes(const void *p, unsigned n) {
        if (gStubFailAlloc) return nullptr;
        OSData *d = new OSData; d->b.assign((const uint8_t *)p, (const uint8_t *)p + n); return d;
    }
    unsigned getLength() const { return (unsigned)b.size(); }
    const void *getBytesNoCopy() const { return b.data(); }
};
struct OSDictionary : OSObject {};
struct OSIterator : OSObject {
    std::vector<OSObject *> list; size_t i = 0;
    OSObject *getNextObject() { return i < list.size() ? list[i++] : nullptr; }
};

// ---- IOKit ----
struct IORegistryEntry : OSObject {
    std::map<std::string, OSObject *> props;
    OSObject *getProperty(const char *k) { auto it = props.find(k); return it == props.end() ? nullptr : it->second; }
    static IORegistryEntry *fromPath(const char *path);
};
struct IOACPIPlatformDevice : IORegistryEntry {
    std::string path;
    IOReturn evaluateObject(const char *name, OSObject **res, OSObject **args, IOItemCount n);
    void release() override {}
};
enum { kIOPCIConfigVendorID = 0, kIOPCIConfigClassCode = 9 };
enum { kIOPCIProbeOptionNeedsScan = 1, kIOPCIProbeOptionDone = 2 };
struct IOPCIDevice : IORegistryEntry {
    uint8_t cfg[256] = {};
    int probes = 0;
    uint8_t configRead8(uint32_t o) { return cfg[o & 255]; }
    uint16_t configRead16(uint32_t o) { return (uint16_t)(cfg[o & 255] | cfg[(o + 1) & 255] << 8); }
    uint32_t configRead32(uint32_t o) { return configRead16(o) | (uint32_t)configRead16(o + 2) << 16; }
    void configWrite16(uint32_t o, uint16_t v) { cfg[o & 255] = (uint8_t)v; cfg[(o + 1) & 255] = (uint8_t)(v >> 8); }
    IOReturn requestProbe(uint32_t) { probes++; return 0; }
    void release() override {}
};
struct IOService : IORegistryEntry {
    virtual bool start(IOService *) { return true; }
    void registerService() {}
    static OSDictionary *serviceMatching(const char *) { return new OSDictionary; }
    static OSIterator *getMatchingServices(OSDictionary *);
};
typedef void *IOLock;
IOLock *IOLockAlloc();
void IOLockLock(IOLock *);
void IOLockUnlock(IOLock *);
void IOLockFree(IOLock *);
void IOSleep(unsigned ms);
bool PE_parse_boot_argn(const char *, void *, int);

// ---- Mach: thread calls and time ----
typedef void *thread_call_param_t;
typedef void (*thread_call_func_t)(thread_call_param_t, thread_call_param_t);
struct stub_thread_call { thread_call_func_t fn; bool pending = false, freed = false; };
typedef stub_thread_call *thread_call_t;
#define kMillisecondScale 1000000
thread_call_t thread_call_allocate(thread_call_func_t, thread_call_param_t);
bool thread_call_enter(thread_call_t);
bool thread_call_enter_delayed(thread_call_t, uint64_t);
bool thread_call_cancel(thread_call_t);
bool thread_call_cancel_wait(thread_call_t);
bool thread_call_free(thread_call_t);
void clock_interval_to_deadline(uint32_t, uint32_t, uint64_t *);
uint64_t mach_absolute_time();
void absolutetime_to_nanoseconds(uint64_t, uint64_t *);

// ---- libc differences ----
#define strtouq strtoull
char *strnstr(const char *, const char *, size_t);

// ---- sysctl ----
struct sysctl_oid { const char *name; void *ptr; int arg; int (*handler)(struct sysctl_oid *, void *, int, struct sysctl_req *); int registered; };
struct sysctl_req { const char *newstr = nullptr; void *newptr = nullptr; std::string out; };
#define CTLTYPE_STRING 0
#define CTLTYPE_QUAD 0
#define CTLFLAG_RW 0
#define CTLFLAG_RD 0
#define CTLFLAG_LOCKED 0
#define OID_AUTO 0
#define SYSCTL_PROC(parent, nbr, name, access, ptr, arg, handler, fmt, descr) \
    static struct sysctl_oid sysctl_##parent##_##name = { #name, ptr, arg, handler, 0 }
#define SYSCTL_INT(parent, nbr, name, access, ptr, val, descr) \
    static struct sysctl_oid sysctl_##parent##_##name = { #name, ptr, val, nullptr, 0 }
#define SYSCTL_OUT(req, p, n) ((req)->out.append((const char *)(p), (size_t)(n)), 0)
int sysctl_handle_string(struct sysctl_oid *, void *buf, size_t len, struct sysctl_req *req);
void sysctl_register_oid(struct sysctl_oid *);
void sysctl_unregister_oid(struct sysctl_oid *);
