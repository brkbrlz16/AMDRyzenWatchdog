# RyzenResetReason

A small kext that shows **why an AMD Ryzen hackintosh last reset or powered
off**. The chipset records the cause in a register; this kext reads it once at
boot and puts it in ioreg as plain text.

It also reports whether the chipset's hardware watchdog could be used. It does
not start it.

- **Read-only.** The registers are mapped without write access.
- **No polling.** It runs once at boot and then does nothing.
- **No dependencies.** Lilu is not needed.

## Requirements

- AMD Zen processor (family 17h or newer). On anything else it does nothing.
- macOS 10.15 or newer. Written for macOS 26 Tahoe.

## Install

1. Copy `RyzenResetReason.kext` to `EFI/OC/Kexts`.
2. Add it to `Kernel -> Add` in `config.plist`. The order doesn't matter.
3. Reboot.

Boot-arg `-ryzenresetoff` stops it from doing anything.

## Reading the result

```
bash reset-reason.sh
```

For earlier boots, taken from the macOS system log:

```
bash reset-reason.sh history
```

Without the script:

```
ioreg -rw0 -d1 -c RyzenResetReason | grep -E "Last reset|Watchdog"
```

## What the reasons mean

| Reason | Usually means |
|---|---|
| Restart by software | A normal restart. **A kernel panic can look the same**, because macOS then restarts the machine itself |
| ACPI power state change | A normal shutdown, or sleep |
| Power button held for 4 seconds | Someone forced it off. It doesn't say why it was frozen |
| Overheated | The machine was cut off to protect it |
| The CPU shut itself down | A crash too severe for a panic log |
| Uncorrected hardware error | A hardware-level fault: memory, power, or an unstable undervolt/overclock |
| The hardware watchdog timer ran out | Something started the watchdog and then hung |
| No reason recorded | The register was empty: the firmware cleared it, or power was lost completely |

## Known limits

- **Reasons can pile up.** Some bits stay set until software clears them. Linux
  clears them on every boot, but this version never writes to the hardware, so
  you may see old reasons next to the new one.
- Some firmware clears the register before macOS starts.
- It can't explain a freeze where the machine never reset by itself.
- History only goes back as far as macOS keeps its log.

## Build

GitHub Actions builds it on every push (`.github/workflows/build.yml`).
Locally:

```
git clone --depth 1 https://github.com/acidanthera/MacKernelSDK.git
make
```

## Credits

- The register locations and the meaning of each bit come from the Linux
  kernel (`arch/x86/kernel/cpu/amd.c` and `drivers/watchdog/sp5100_tco.c`).
  No code was copied.
- [MacKernelSDK](https://github.com/acidanthera/MacKernelSDK) by Acidanthera.
- Written with Claude (Anthropic) as AI contributor.

## License

MIT, see `LICENSE`.
