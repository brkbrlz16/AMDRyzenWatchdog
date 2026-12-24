//
//  ResetDecode.hpp
//  RyzenResetReason
//
//  Register layout and decoding only, with no IOKit code.
//  reset-reason.sh has the same table; keep the two in sync.
//
//  Copyright (c) 2026 brkbrlz16. MIT License, see LICENSE.
//

#ifndef ResetDecode_hpp
#define ResetDecode_hpp

#include <stdint.h>

// AMD FCH "ACPI MMIO" block. The PM registers start at +0x300 and the
// watchdog registers at +0xB00. Same place on every Zen processor so far.
static constexpr uint64_t kFchBase       = 0xFED80000ULL;
static constexpr uint32_t kFchSize       = 0x1000;
static constexpr uint32_t kPmDecodeEn    = 0x300;  // 8 bit
static constexpr uint32_t kPmDecodeEn3   = 0x303;  // 8 bit
static constexpr uint32_t kPmIsaControl  = 0x304;  // 8 bit
static constexpr uint32_t kPmResetStatus = 0x3C0;  // 32 bit
static constexpr uint32_t kWdtControl    = 0xB00;  // 32 bit
static constexpr uint32_t kWdtCount      = 0xB04;  // 32 bit

static constexpr uint8_t  kDecodeWdtOn   = 1u << 7;  // PM 00
static constexpr uint8_t  kWdtOffMask    = 3u << 2;  // PM 03
static constexpr uint8_t  kMmioOn        = 1u << 1;  // PM 04

static constexpr uint32_t kWdtRunning    = 1u << 0;
static constexpr uint32_t kWdtFired      = 1u << 1;
static constexpr uint32_t kWdtDisabled   = 1u << 3;

struct ResetText { uint8_t bit; const char *text; };

static const ResetText kResetTexts[] = {
    {  0, "Overheated: the thermal trip pin shut the machine off" },
    {  1, "Power button held for 4 seconds (forced power-off)" },
    {  2, "The shutdown pin was triggered" },
    {  4, "Remote management power-off" },
    {  9, "Overheated: the CPU hit its internal thermal limit" },
    { 16, "The hardware reset pin was triggered" },
    { 17, "PCI reset by software" },
    { 18, "Restart by software (0x04)" },
    { 19, "Restart by software (0x06)" },
    { 20, "Full power-cycle restart by software (0x0E)" },
    { 21, "ACPI power state change (shutdown or sleep)" },
    { 22, "The keyboard controller reset line was triggered" },
    { 23, "The CPU shut itself down (often a triple fault)" },
    { 24, "The firmware's failed-boot timer ran out" },
    { 25, "The hardware watchdog timer ran out" },
    { 26, "Remote management reset" },
    { 27, "Uncorrected hardware error (data fabric sync flood)" },
    { 29, "Warm reset handshake failed inside the chipset" },
    { 30, "Parity error" },
    { 31, "Sync flood triggered by software" },
};
static constexpr unsigned kResetTextCount = sizeof(kResetTexts) / sizeof(kResetTexts[0]);

// Appends src to dst (always terminated). Returns the new length.
static inline uint32_t appendText(char *dst, uint32_t size, uint32_t len, const char *src) {
    while (*src && len + 1 < size) dst[len++] = *src++;
    dst[len] = '\0';
    return len;
}

// Writes the reasons as one line, "; " between them. Returns how many.
static inline unsigned describeReset(uint32_t raw, char *out, uint32_t size) {
    uint32_t len = appendText(out, size, 0, "");
    if (raw == 0xFFFFFFFFu) {
        appendText(out, size, 0, "Cannot be read on this machine");
        return 0;
    }
    unsigned count = 0;
    for (unsigned i = 0; i < kResetTextCount; i++) {
        if (!(raw & (1u << kResetTexts[i].bit))) continue;
        if (count++) len = appendText(out, size, len, "; ");
        len = appendText(out, size, len, kResetTexts[i].text);
    }
    if (!count)
        appendText(out, size, 0, raw ? "No known reason (see the raw value)"
                                     : "No reason recorded");
    return count;
}

struct WatchdogRegs {
    uint8_t  pm00, pm03, pm04;
    bool     ctrlRead;       // control and count were read
    uint32_t ctrl, count;
};

static inline const char *describeWatchdog(const WatchdogRegs &r) {
    if (r.pm00 == 0xFF && r.pm03 == 0xFF && r.pm04 == 0xFF)
        return "Cannot be read on this machine";
    if (!r.ctrlRead || r.ctrl == 0xFFFFFFFFu)
        return "Its registers are hidden, so its state is unknown";
    if ((r.pm03 & kWdtOffMask) || !(r.pm00 & kDecodeWdtOn))
        return "Switched off by the firmware (may be possible to switch on)";
    if (r.ctrl & kWdtDisabled)
        return "Reports itself as disabled (probably not usable)";
    if (r.ctrl & kWdtRunning)
        return "Available and already running";
    return "Available, not running";
}

#endif /* ResetDecode_hpp */
