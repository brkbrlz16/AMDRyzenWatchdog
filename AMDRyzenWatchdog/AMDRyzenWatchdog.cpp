//
//  AMDRyzenWatchdog.cpp
//  AMDRyzenWatchdog
//
//  Always, once at boot (read-only):
//    - reads why the chipset last reset or powered off, and the state of its
//      hardware watchdog, and publishes both as text in ioreg
//
//  Only if EnableWatchdog is true in Info.plist:
//    1. waits for macOS to list the PCI devices (at most a few seconds)
//    2. checks for a supported chipset, and that no device uses the address
//       range the watchdog appears at
//    3. starts the watchdog and signals it every SignalSeconds
//    If the kernel freezes, the signals stop and the chipset resets the
//    machine after TimeoutSeconds. The watchdog is stopped for sleep,
//    shutdown and restart, and started again on wake.
//
//  Boot-arg:
//    -ryzenwdoff   do nothing at all (safety switch)
//
//  Copyright (c) 2026 brkbrlz16. MIT License, see LICENSE.
//

#include "AMDRyzenWatchdog.hpp"

#include <IOKit/IOLib.h>
#include <IOKit/IOMessage.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
#include <sys/sysctl.h>

#define super IOService
OSDefineMetaClassAndStructors(AMDRyzenWatchdog, IOService)

static const char *const kVersion = "0.2.2";

static constexpr uint64_t kSecond    = 1000000000ULL;
static constexpr uint32_t kTestValue = 1;

// AMD's FCH SMBus function (00:14.0). Its revision tells the chipset generation;
// from 0x51 on, the watchdog has the register layout used here.
static constexpr uint32_t kFchVendor  = 0x1022;
static constexpr uint32_t kFchDevice  = 0x790B;
static constexpr uint32_t kFchMinRev  = 0x51;

static AMDRyzenWatchdog *gInstance = nullptr;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

struct MmioBus {
    volatile uint8_t *base;
    uint8_t  rd8 (uint32_t off)             { return base[off]; }
    void     wr8 (uint32_t off, uint8_t v)  { base[off] = v; }
    uint32_t rd32(uint32_t off)             { return *reinterpret_cast<volatile uint32_t *>(base + off); }
    void     wr32(uint32_t off, uint32_t v) { *reinterpret_cast<volatile uint32_t *>(base + off) = v; }
};

static inline MmioBus busFor(IOMemoryMap *map) {
    return { reinterpret_cast<volatile uint8_t *>(map->getVirtualAddress()) };
}

static inline void cpuidRaw(uint32_t leaf, uint32_t r[4]) {
    asm volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3])
                         : "a"(leaf), "c"(0));
}

// AMD family 17h or newer, and not inside a virtual machine.
static bool isZen() {
    uint32_t r[4];
    cpuidRaw(0, r);
    if (r[1] != 0x68747541 || r[3] != 0x69746E65 || r[2] != 0x444D4163)  // AuthenticAMD
        return false;
    cpuidRaw(1, r);
    if (r[2] & (1u << 31)) return false;                                  // hypervisor
    uint32_t family = (r[0] >> 8) & 0xF;
    if (family == 0xF) family += (r[0] >> 20) & 0xFF;
    return family >= 0x17;
}

static IOMemoryMap *mapFch(bool writable) {
    IOMemoryDescriptor *mem = IOMemoryDescriptor::withPhysicalAddress(
        static_cast<IOPhysicalAddress>(kFchBase), kFchSize,
        writable ? kIODirectionInOut : kIODirectionIn);
    if (!mem) return nullptr;
    IOMemoryMap *map = mem->map(kIOMapInhibitCache | (writable ? 0 : kIOMapReadOnly));
    mem->release();   // the map keeps its own reference
    return map;
}

// Reads a little-endian number from an OSData property such as "vendor-id".
static bool propNumber(IOService *dev, const char *name, uint32_t &out) {
    OSObject *obj = dev->copyProperty(name);
    OSData *data = OSDynamicCast(OSData, obj);
    bool ok = false;
    if (data && data->getLength() >= 1) {
        out = 0;
        const uint32_t len = data->getLength() < 4 ? data->getLength() : 4;
        memcpy(&out, data->getBytesNoCopy(), len);
        ok = true;
    }
    OSSafeReleaseNULL(obj);
    return ok;
}

static uint64_t settingNumber(IOService *svc, const char *name, uint64_t fallback) {
    OSObject *obj = svc->copyProperty(name);
    OSNumber *num = OSDynamicCast(OSNumber, obj);
    const uint64_t value = num ? num->unsigned64BitValue() : fallback;
    OSSafeReleaseNULL(obj);
    return value;
}

// ---------------------------------------------------------------------------
// sysctl debug.amdryzenwatchdog_test (root only to write)
// ---------------------------------------------------------------------------

static int testSysctl SYSCTL_HANDLER_ARGS {
    int value = 0;
    const int err = sysctl_handle_int(oidp, &value, 0, req);
    if (err || !req->newptr) return err;
    if (value != static_cast<int>(kTestValue) || !gInstance) return EINVAL;
    return gInstance->startTest() == kIOReturnSuccess ? 0 : ENXIO;
}

SYSCTL_PROC(_debug, OID_AUTO, amdryzenwatchdog_test,
            CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, testSysctl, "I",
            "Write 1 to stop the watchdog signal: the machine will reset");

// ---------------------------------------------------------------------------
// Boot
// ---------------------------------------------------------------------------

bool AMDRyzenWatchdog::start(IOService *provider) {
    char arg[16];
    if (PE_parse_boot_argn("-ryzenwdoff", arg, sizeof(arg))) return false;
    if (!super::start(provider)) return false;

    setProperty("Version", kVersion);

    if (!isZen()) {
        setProperty("Status", "Not an AMD Ryzen processor, nothing was read");
        return true;
    }

    IOMemoryMap *map = mapFch(false);
    if (!map) {
        setProperty("Status", "Could not map the chipset registers");
        return true;
    }
    readReset(map);
    map->release();
    setProperty("Status", "OK");

    OSObject *enable = copyProperty("EnableWatchdog");
    const bool enabled = enable == kOSBooleanTrue;
    OSSafeReleaseNULL(enable);
    if (!enabled) {
        setProperty("Watchdog", "Off (EnableWatchdog is false)");
        return true;
    }

    times = checkTimes(settingNumber(this, "SignalSeconds", 30),
                       settingNumber(this, "TimeoutSeconds", 120));
    if (times.usedDefaults)
        setProperty("Watchdog note", "SignalSeconds or TimeoutSeconds is not valid, using 30 and 120");
    setProperty("Signal seconds", times.signal, 32);
    setProperty("Timeout seconds", times.timeout, 32);
    setProperty("Watchdog", "Starting");

    // The checks wait for PCI, so they get their own thread.
    lock = IOLockAlloc();
    thread_t thread = nullptr;
    retain();
    if (!lock || kernel_thread_start(setupThread, this, &thread) != KERN_SUCCESS) {
        release();
        setProperty("Watchdog", "Not started: out of memory");
        return true;
    }
    thread_deallocate(thread);
    return true;
}

void AMDRyzenWatchdog::readReset(IOMemoryMap *map) {
    MmioBus fch = busFor(map);
    const uint32_t reset = fch.rd32(kPmResetStatus);

    WatchdogRegs w = {};
    w.pm00 = fch.rd8(kPmDecodeEn);
    w.pm03 = fch.rd8(kPmDecodeEn3);
    w.pm04 = fch.rd8(kPmIsaControl);
    if ((w.pm04 & kMmioOn) && w.pm04 != 0xFF) {
        w.ctrl     = fch.rd32(kWdtControl);
        w.count    = fch.rd32(kWdtCount);
        w.ctrlRead = true;
    }

    char text[1400];
    if (describeReset(reset, text, sizeof(text)) > 1)
        setProperty("Last reset note",
                    "More than one reason is set; some may be from earlier resets");
    setProperty("Last reset", text);
    snprintf(text, sizeof(text), "0x%08x", reset);
    setProperty("Last reset raw", text);

    setProperty("Watchdog hardware", describeWatchdog(w));
    if (w.ctrlRead)
        snprintf(text, sizeof(text), "pm00=0x%02x pm03=0x%02x pm04=0x%02x ctrl=0x%08x count=0x%08x",
                 w.pm00, w.pm03, w.pm04, w.ctrl, w.count);
    else
        snprintf(text, sizeof(text), "pm00=0x%02x pm03=0x%02x pm04=0x%02x ctrl=not read",
                 w.pm00, w.pm03, w.pm04);
    setProperty("Watchdog raw", text);
}

// ---------------------------------------------------------------------------
// Watchdog setup, on its own thread
// ---------------------------------------------------------------------------

void AMDRyzenWatchdog::setupThread(void *arg, wait_result_t) {
    AMDRyzenWatchdog *self = static_cast<AMDRyzenWatchdog *>(arg);
    self->setupWatchdog();
    self->release();
    thread_terminate(current_thread());
}

// Returns nullptr if the watchdog can be started, or the reason it can't.
const char *AMDRyzenWatchdog::findProblem() {
    OSDictionary *match = serviceMatching("IOPCIDevice");
    IOService *any = match ? waitForMatchingService(match, 20 * kSecond) : nullptr;
    OSSafeReleaseNULL(match);
    if (!any) return "Not started: macOS listed no PCI devices";

    // Let the PCI tree settle, but don't wait for a driver that hangs.
    IOService *bridge = any->getProvider();
    while (IOService *up = bridge ? bridge->getProvider() : nullptr) {
        if (!up->metaCast("IOPCIDevice") || !up->getProvider()) break;
        bridge = up->getProvider();   // climb to the first bridge
    }
    if (bridge) bridge->waitQuiet(5 * kSecond);
    any->release();

    match = serviceMatching("IOPCIDevice");
    OSIterator *it = match ? getMatchingServices(match) : nullptr;
    OSSafeReleaseNULL(match);
    if (!it) return "Not started: could not list the PCI devices";

    bool fchFound = false, fchSupported = false, conflict = false;
    unsigned entries = 0;
    while (OSObject *obj = it->getNextObject()) {
        IOService *dev = OSDynamicCast(IOService, obj);
        if (!dev) continue;

        uint32_t vendor = 0, device = 0, rev = 0;
        if (propNumber(dev, "vendor-id", vendor) && propNumber(dev, "device-id", device) &&
            vendor == kFchVendor && device == kFchDevice) {
            fchFound = true;
            fchSupported = propNumber(dev, "revision-id", rev) && rev >= kFchMinRev;
        }

        OSObject *addrObj = dev->copyProperty("assigned-addresses");
        OSData *addr = OSDynamicCast(OSData, addrObj);
        if (addr) {
            const uint32_t *cell = static_cast<const uint32_t *>(addr->getBytesNoCopy());
            for (unsigned n = addr->getLength() / 20; n; n--, cell += 5) {
                entries++;
                if (!entryUsesWindow(cell)) continue;
                conflict = true;
                setProperty("Watchdog conflict", dev->getName());
            }
        }
        OSSafeReleaseNULL(addrObj);
    }
    it->release();

    if (!fchFound)     return "Not started: AMD's chipset device (1022:790b) was not found";
    if (!fchSupported) return "Not started: this chipset generation is not supported";
    if (!entries)      return "Not started: could not check which addresses are in use";
    if (conflict)      return "Not started: another device uses the watchdog's address";
    return nullptr;
}

void AMDRyzenWatchdog::setupWatchdog() {
    hwMap    = mapFch(true);
    workLoop = IOWorkLoop::workLoop();
    timer    = IOTimerEventSource::timerEventSource(this, timerFired);
    if (!hwMap || !workLoop || !timer || workLoop->addEventSource(timer) != kIOReturnSuccess) {
        setProperty("Watchdog", "Not started: out of memory");
        return;
    }

    // Without the sleep messages it could reset a sleeping machine. Ask for them
    // before the checks, so a sleep that begins during the checks is noticed.
    IONotifier *notifier = registerPrioritySleepWakeInterest(powerEvent, this);
    if (!notifier) {
        setProperty("Watchdog", "Not started: no sleep and shutdown messages");
        return;
    }
    if (const char *problem = findProblem()) {
        notifier->remove();
        setProperty("Watchdog", problem);
        return;
    }

    // From here on macOS holds pointers into this kext, so it must never be
    // unloaded. This reference is never released.
    retain();

    IOLockLock(lock);
    ready = true;
    armLocked();            // does nothing if asleep; resume() then starts it
    const bool usable = ready;
    IOLockUnlock(lock);

    if (usable) {
        gInstance = this;
        sysctl_register_oid(&sysctl__debug_amdryzenwatchdog_test);
    }
}

// ---------------------------------------------------------------------------
// Running
// ---------------------------------------------------------------------------

void AMDRyzenWatchdog::scheduleSignal() {
    AbsoluteTime interval, leeway;
    nanoseconds_to_absolutetime(times.signal * kSecond, &interval);
    nanoseconds_to_absolutetime(times.signal * kSecond / 10, &leeway);   // lets macOS combine wakeups
    timer->setTimeout(kIOTimeOptionsWithLeeway, interval, leeway);
}

void AMDRyzenWatchdog::armLocked() {
    if (!ready || running || paused || stopped) return;
    MmioBus fch = busFor(hwMap);
    const ArmResult result = armWatchdog(fch, times.timeout);
    if (result != ArmResult::ok) {
        ready = false;
        setProperty("Watchdog", armError(result));
        return;
    }
    running = true;
    setProperty("Watchdog", "Running");
    scheduleSignal();
}

void AMDRyzenWatchdog::timerFired(OSObject *owner, IOTimerEventSource *) {
    if (AMDRyzenWatchdog *self = OSDynamicCast(AMDRyzenWatchdog, owner)) self->onTimer();
}

void AMDRyzenWatchdog::onTimer() {
    IOLockLock(lock);
    if (running && !testing) {
        MmioBus fch = busFor(hwMap);
        const uint32_t left = signalWatchdog(fch);
        signals++;
        setProperty("Signals sent", signals, 32);
        setProperty("Seconds left at last signal", left, 32);
        setProperty("Watchdog", left < times.timeout ? "Running"
                                                     : "Running, but its timer is not counting down");
        scheduleSignal();
    }
    IOLockUnlock(lock);
}

void AMDRyzenWatchdog::pause(const char *why, bool forGood) {
    IOLockLock(lock);
    paused = true;
    if (forGood) stopped = true;
    if (running) {
        MmioBus fch = busFor(hwMap);
        stopWatchdog(fch);
        running = false;
        testing = false;
        setProperty("Watchdog", why);
    }
    IOLockUnlock(lock);
    timer->cancelTimeout();
}

void AMDRyzenWatchdog::resume() {
    IOLockLock(lock);
    paused = false;
    armLocked();
    IOLockUnlock(lock);
}

IOReturn AMDRyzenWatchdog::startTest() {
    IOLockLock(lock);
    const bool ok = running;
    if (ok) {
        testing = true;
        setProperty("Watchdog", "Test running: the signal is off, the machine will reset");
    }
    IOLockUnlock(lock);
    return ok ? kIOReturnSuccess : kIOReturnNotReady;
}

IOReturn AMDRyzenWatchdog::powerEvent(void *target, void *, UInt32 type, IOService *,
                                      void *arg, vm_size_t) {
    AMDRyzenWatchdog *self = static_cast<AMDRyzenWatchdog *>(target);
    switch (type) {
        case kIOMessageSystemWillSleep:
            self->pause("Paused for sleep", false);
            break;
        case kIOMessageSystemWillPowerOff:
        case kIOMessageSystemWillRestart:
            self->pause("Stopped for shutdown", true);
            break;
        case kIOMessageSystemWillNotSleep:
        case kIOMessageSystemWillPowerOn:
        case kIOMessageSystemHasPoweredOn:
            self->resume();
            break;
        default:
            return kIOReturnUnsupported;
    }
    // Done already, macOS doesn't need to wait for us.
    if (arg) static_cast<IOPowerStateChangeNotification *>(arg)->returnValue = 0;
    return kIOReturnSuccess;
}
