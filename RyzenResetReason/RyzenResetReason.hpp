//
//  RyzenResetReason.hpp
//  RyzenResetReason
//
//  Shows why an AMD Ryzen machine last reset or powered off. Read-only.
//
//  Copyright (c) 2026 brkbrlz16. MIT License, see LICENSE.
//

#ifndef RyzenResetReason_hpp
#define RyzenResetReason_hpp

#include <IOKit/IOService.h>

class RyzenResetReason : public IOService {
    OSDeclareDefaultStructors(RyzenResetReason)

public:
    bool start(IOService *provider) override;
};

#endif /* RyzenResetReason_hpp */
