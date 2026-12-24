//
//  RyzenResetReason.cpp
//  RyzenResetReason
//
//  Runs once at boot:
//    1. checks for an AMD Zen processor (family 17h or newer)
//    2. maps the chipset's (FCH) register page read-only
//    3. reads the reset status register and the watchdog's state
//    4. publishes both as text in ioreg and writes one line to the system log
//
//  It never writes to the hardware: the mapping itself is read-only.
//  There are no timers and nothing runs after start().
//
//  Boot-arg:
//    -ryzenresetoff   do nothing at all (safety switch)
//
//  Copyright (c) 2026 brkbrlz16. MIT License, see LICENSE.
//

#include "RyzenResetReason.hpp"
#include "ResetDecode.hpp"

#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>

#define super IOService
OSDefineMetaClassAndStructors(RyzenResetReason, IOService)

static const char *const kVersion = "0.1.0";

static inline uint32_t rd32(const volatile uint8_t *base, uint32_t off) {
    return *reinterpret_cast<const volatile uint32_t *>(base + off);
}

static inline uint8_t rd8(const volatile uint8_t *base, uint32_t off) {
    return base[off];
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

bool RyzenResetReason::start(IOService *provider) {
    char arg[16];
    if (PE_parse_boot_argn("-ryzenresetoff", arg, sizeof(arg))) return false;
    if (!super::start(provider)) return false;

    setProperty("Version", kVersion);

    if (!isZen()) {
        setProperty("Status", "Not an AMD Ryzen processor, nothing was read");
        return true;
    }

    IOMemoryDescriptor *mem = IOMemoryDescriptor::withPhysicalAddress(
        static_cast<IOPhysicalAddress>(kFchBase), kFchSize, kIODirectionIn);
    IOMemoryMap *map = mem ? mem->map(kIOMapInhibitCache | kIOMapReadOnly) : nullptr;
    if (!map) {
        setProperty("Status", "Could not map the chipset registers");
        OSSafeReleaseNULL(mem);
        return true;
    }
    const volatile uint8_t *fch =
        reinterpret_cast<const volatile uint8_t *>(map->getVirtualAddress());

    const uint32_t reset = rd32(fch, kPmResetStatus);

    WatchdogRegs w = {};
    w.pm00 = rd8(fch, kPmDecodeEn);
    w.pm03 = rd8(fch, kPmDecodeEn3);
    w.pm04 = rd8(fch, kPmIsaControl);
    if ((w.pm04 & kMmioOn) && w.pm04 != 0xFF) {
        w.ctrl     = rd32(fch, kWdtControl);
        w.count    = rd32(fch, kWdtCount);
        w.ctrlRead = true;
    }

    map->release();
    mem->release();

    char text[1400];
    const unsigned reasons = describeReset(reset, text, sizeof(text));
    setProperty("Status", "OK");
    setProperty("Last reset", text);
    if (reasons > 1)
        setProperty("Last reset note",
                    "More than one reason is set; some may be from earlier resets");
    snprintf(text, sizeof(text), "0x%08x", reset);
    setProperty("Last reset raw", text);

    setProperty("Watchdog", describeWatchdog(w));
    if (w.ctrlRead)
        snprintf(text, sizeof(text), "pm00=0x%02x pm03=0x%02x pm04=0x%02x ctrl=0x%08x count=0x%08x",
                 w.pm00, w.pm03, w.pm04, w.ctrl, w.count);
    else
        snprintf(text, sizeof(text), "pm00=0x%02x pm03=0x%02x pm04=0x%02x ctrl=not read",
                 w.pm00, w.pm03, w.pm04);
    setProperty("Watchdog raw", text);

    // Only a number here: macOS can hide text from kexts as <private> in the
    // system log. "reset-reason.sh history" turns it back into words.
    IOLog("RyzenResetReason: reset=0x%08x\n", reset);
    return true;
}
