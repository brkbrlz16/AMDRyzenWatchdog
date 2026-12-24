//
//  WatchdogHw.hpp
//  AMDRyzenWatchdog
//
//  Everything that writes to the watchdog, plus the settings and address
//  checks. No IOKit code, so it can be tested outside the kernel.
//
//  Bus is anything with rd8/wr8/rd32/wr32 on offsets into the FCH page.
//
//  Copyright (c) 2026 brkbrlz16. MIT License, see LICENSE.
//

#ifndef WatchdogHw_hpp
#define WatchdogHw_hpp

#include "ResetDecode.hpp"

static constexpr uint32_t kWdtPowerOff  = 1u << 2;  // 1 = power off, 0 = reset
static constexpr uint32_t kWdtTrigger   = 1u << 7;  // "still alive"
static constexpr uint8_t  kWdtOneSecond = 3u << 0;  // PM 03

// Switching the watchdog on makes it answer here as well. This kext only uses
// the address inside the FCH page, but the range must not belong to anything.
static constexpr uint64_t kWdtWindowBase = 0xFEB00000ULL;
static constexpr uint64_t kWdtWindowSize = 0x1000;

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

struct WatchdogTimes { uint32_t signal, timeout; bool usedDefaults; };

// At least one signal may be missed. Anything else falls back to 30 / 120.
static inline WatchdogTimes checkTimes(uint64_t signal, uint64_t timeout) {
    if (signal >= 5 && signal <= 300 && timeout >= 30 && timeout <= 600 && timeout >= 2 * signal)
        return { static_cast<uint32_t>(signal), static_cast<uint32_t>(timeout), false };
    return { 30, 120, true };
}

// ---------------------------------------------------------------------------
// Address check
// ---------------------------------------------------------------------------

// True if one "assigned-addresses" entry (5 cells) overlaps the window.
static inline bool entryUsesWindow(const uint32_t cell[5]) {
    const uint32_t space = (cell[0] >> 24) & 3;       // 0 config, 1 I/O, 2 and 3 memory
    if (space < 2) return false;
    const uint64_t start = (static_cast<uint64_t>(cell[1]) << 32) | cell[2];
    const uint64_t size  = (static_cast<uint64_t>(cell[3]) << 32) | cell[4];
    if (!size) return false;
    const uint64_t last = start + size - 1;
    return start < kWdtWindowBase + kWdtWindowSize && last >= kWdtWindowBase;
}

// ---------------------------------------------------------------------------
// The watchdog itself
// ---------------------------------------------------------------------------

enum class ArmResult { ok, hidden, noDecode, disabled, noStart };

static inline const char *armError(ArmResult r) {
    switch (r) {
        case ArmResult::ok:       return "";
        case ArmResult::hidden:   return "Not started: its registers cannot be read";
        case ArmResult::noDecode: return "Not started: the chipset ignored the main switch";
        case ArmResult::disabled: return "Not started: the watchdog still reports itself as disabled";
        case ArmResult::noStart:  return "Not started: the timer did not start";
    }
    return "Not started";
}

template <class Bus>
static ArmResult armWatchdog(Bus &bus, uint32_t timeout) {
    const uint8_t pm00 = bus.rd8(kPmDecodeEn);
    const uint8_t pm03 = bus.rd8(kPmDecodeEn3);
    const uint8_t pm04 = bus.rd8(kPmIsaControl);
    if (pm04 == 0xFF || !(pm04 & kMmioOn)) return ArmResult::hidden;

    auto undo = [&](ArmResult r) {
        bus.wr8(kPmDecodeEn3, pm03);
        bus.wr8(kPmDecodeEn, pm00);
        return r;
    };

    if (!(pm00 & kDecodeWdtOn)) {
        bus.wr8(kPmDecodeEn, pm00 | kDecodeWdtOn);
        if (!(bus.rd8(kPmDecodeEn) & kDecodeWdtOn)) return undo(ArmResult::noDecode);
    }
    bus.wr8(kPmDecodeEn3, static_cast<uint8_t>((pm03 & ~kWdtOffMask) | kWdtOneSecond));

    uint32_t ctrl = bus.rd32(kWdtControl);
    if (ctrl == 0xFFFFFFFFu) return undo(ArmResult::hidden);
    if (ctrl & kWdtDisabled) return undo(ArmResult::disabled);

    // Load the time first, so it never starts from zero. Then stop, start and
    // signal, each as its own write.
    ctrl &= ~(kWdtPowerOff | kWdtTrigger);
    bus.wr32(kWdtCount, timeout);
    ctrl &= ~kWdtRunning;
    bus.wr32(kWdtControl, ctrl);
    ctrl &= ~kWdtFired;
    ctrl |= kWdtRunning;
    bus.wr32(kWdtControl, ctrl);
    bus.wr32(kWdtControl, ctrl | kWdtTrigger);

    if (!(bus.rd32(kWdtControl) & kWdtRunning)) return undo(ArmResult::noStart);
    return ArmResult::ok;
}

// Sends one signal. Returns the seconds that were left before it.
template <class Bus>
static uint32_t signalWatchdog(Bus &bus) {
    const uint32_t left = bus.rd32(kWdtCount);
    const uint32_t ctrl = bus.rd32(kWdtControl);
    bus.wr32(kWdtControl, (ctrl & ~kWdtFired) | kWdtTrigger);
    return left;
}

template <class Bus>
static void stopWatchdog(Bus &bus) {
    const uint32_t ctrl = bus.rd32(kWdtControl);
    bus.wr32(kWdtControl, ctrl & ~(kWdtRunning | kWdtFired | kWdtTrigger));
}

#endif /* WatchdogHw_hpp */
