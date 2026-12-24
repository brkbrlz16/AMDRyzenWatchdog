//
//  AMDRyzenWatchdog.hpp
//  AMDRyzenWatchdog
//
//  Shows why an AMD Ryzen machine last reset, and can restart it when the
//  macOS kernel is completely frozen.
//
//  Copyright (c) 2026 brkbrlz16. MIT License, see LICENSE.
//

#ifndef AMDRyzenWatchdog_hpp
#define AMDRyzenWatchdog_hpp

#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOService.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOWorkLoop.h>

#include "WatchdogHw.hpp"

class AMDRyzenWatchdog : public IOService {
    OSDeclareDefaultStructors(AMDRyzenWatchdog)

public:
    bool start(IOService *provider) override;

    // Called by the sysctl. Stops the signal, so the machine must reset.
    IOReturn startTest();

private:
    void readReset(IOMemoryMap *map);
    void setupWatchdog();
    const char *findProblem();
    void armLocked();
    void pause(const char *why, bool forGood);
    void resume();
    void onTimer();
    void scheduleSignal();

    static void setupThread(void *arg, wait_result_t);
    static void timerFired(OSObject *owner, IOTimerEventSource *sender);
    static IOReturn powerEvent(void *target, void *refCon, UInt32 type, IOService *provider,
                               void *arg, vm_size_t argSize);

    IOLock             *lock     { nullptr };
    IOMemoryMap        *hwMap    { nullptr };   // writable, only if enabled
    IOWorkLoop         *workLoop { nullptr };
    IOTimerEventSource *timer    { nullptr };
    WatchdogTimes       times    { 30, 120, false };
    uint32_t            signals  { 0 };

    // All under lock
    bool ready    { false };   // checks passed, may be started
    bool running  { false };
    bool paused   { false };   // asleep or shutting down
    bool stopped  { false };   // shutting down, never start again
    bool testing  { false };
};

#endif /* AMDRyzenWatchdog_hpp */
