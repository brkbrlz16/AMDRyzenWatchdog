# AMDRyzenWatchdog

A small kext for AMD Ryzen hackintoshes that does two things:

1. **Tells you why the machine last reset or powered off.** The chipset records
   the cause; the kext reads it once at boot and shows it as plain text.
2. **Restarts the machine when macOS is completely frozen** (optional, off by
   default), using the watchdog timer built into AMD's chipset.

No dependencies. Lilu is not needed.

## Why a watchdog, if macOS has one?

macOS's own watchdog is software. It catches a stuck WindowServer (most GPU
driver freezes) and restarts with a panic log. If the kernel itself is frozen,
that software can't run either, and the machine sits there until you hold the
power button. The hardware timer keeps counting regardless.

The default timeout is longer than macOS's own (about 95 to 120 seconds), so
macOS normally gets the first chance and can save its panic log.

## Requirements

- AMD Zen processor (family 17h or newer). On anything else it does nothing.
- macOS 10.15 or newer. Developed on macOS 26 Tahoe.

## Tested on

| Machine | CPU | macOS | Result |
|---|---|---|---|
| Huawei MateBook 16 | Ryzen 7 5800H | 26.7.1 Tahoe | Reset reason, watchdog test, and an 8-hour sleep with background wakes all work |

If you try it on something else, please open an issue with the script's output,
whether it works or not.

## Install

1. Copy `AMDRyzenWatchdog.kext` to `EFI/OC/Kexts`.
2. Add it to `Kernel -> Add` in `config.plist`. The order doesn't matter.
3. Reboot, then run `bash ryzen-watchdog.sh`.

If you used RyzenResetReason 0.1, remove it from both places. This replaces it.

Boot-arg `-ryzenwdoff` stops the kext from doing anything.

## Script

| Command | What it does |
|---|---|
| `bash ryzen-watchdog.sh` | Last reset reason, whether macOS shut down cleanly, watchdog state |
| `bash ryzen-watchdog.sh install` | Saves one line per boot at login. Nothing keeps running |
| `bash ryzen-watchdog.sh history` | Shows the saved lines |
| `bash ryzen-watchdog.sh uninstall` | Removes what `install` added |
| `bash ryzen-watchdog.sh test` | Proves the watchdog works by **resetting the machine** |

Boots where you never log in are not saved in the history.

## Turning the watchdog on

It writes to the hardware and can reset the machine without warning, so try it
when nothing important is open.

1. In `AMDRyzenWatchdog.kext/Contents/Info.plist`, under `IOKitPersonalities`,
   set `EnableWatchdog` to `true`. Reboot.
2. Run the script. It should say `Watchdog: Running`. After 30 seconds or more,
   run it again: the seconds left at the last signal should be about 90.
3. Run `bash ryzen-watchdog.sh test`. The machine should reset within two
   minutes. Ideally the reason is then "The hardware watchdog timer ran out",
   but some machines may record it differently.

| Setting | Default | Allowed |
|---|---|---|
| `EnableWatchdog` | `false` | `true` / `false` |
| `SignalSeconds` | 30 | 5 to 300 |
| `TimeoutSeconds` | 120 | 30 to 600, at least twice `SignalSeconds` |

Invalid times fall back to the defaults. Updating the kext replaces
`Info.plist`, so set these again afterwards. If you use the history, also run
`bash ryzen-watchdog.sh install` again, so it uses the new script.

**After a freeze, wait for the timeout before holding the power button.**
Otherwise the reason is lost.

### What it does and doesn't cover

- Starts a few seconds into boot, as soon as macOS has listed the PCI devices.
  Freezes before that are not covered.
- Stopped during sleep, shutdown and restart. A freeze while going to sleep, or
  in the first moments of waking, is not covered.
- Also paused during background wakes with the screen off (Power Nap,
  "DarkWake"). macOS only tells kexts like this one about full wakes.
- If only the screen is frozen and the kernel still runs, it does nothing. That
  is macOS's own watchdog's job.
- If macOS freezes on every boot, the machine keeps restarting until you pick
  something else in the OpenCore picker.
- A watchdog reset leaves no panic log.

### Safety checks

It stays off, and says why, if:

- AMD's chipset device (`1022:790b`) is missing or too old
- another PCI device uses `0xFEB00000`, where the watchdog also appears once it
  is switched on
- the chipset doesn't accept the change; the original values are then put back

## What the reasons mean

| Reason | Usually means |
|---|---|
| Restart by software | A normal restart. **A kernel panic can look the same**, so check whether macOS shut down cleanly |
| ACPI power state change | A normal shutdown, or the power was cut outside the chipset's control |
| Power button held for 4 seconds | Someone forced it off |
| Overheated | The machine was cut off to protect it |
| The CPU shut itself down | A crash too severe for a panic log |
| Uncorrected hardware error | Memory, power, or an unstable undervolt/overclock |
| The hardware watchdog timer ran out | The kernel was frozen and the watchdog reset it |
| No reason recorded | The firmware cleared it, or power was lost completely |

- **Forced power-off:** on some laptops the embedded controller cuts the power
  itself. The chipset then records the same reason as for a normal shutdown
  (seen on a Huawei MateBook 16). The clean shutdown line tells them apart.
- **Dual boot:** the reason belongs to whatever ran last. If you came from
  Windows, it describes how Windows ended, while the clean shutdown line is
  about the last macOS session.
- **Old reasons:** some bits may stay set until software clears them. Linux
  does that at every boot; this kext doesn't. If several reasons are shown,
  some may be old.

## Build

GitHub Actions builds it on every push. Locally:

```
git clone --depth 1 https://github.com/acidanthera/MacKernelSDK.git
make
```

## Credits

- Register locations, bit meanings and the start-up order come from the Linux
  kernel (`arch/x86/kernel/cpu/amd.c`, `drivers/watchdog/sp5100_tco.c`). No
  code was copied.
- [MacKernelSDK](https://github.com/acidanthera/MacKernelSDK) by Acidanthera.
- Written with Claude (Anthropic) as AI contributor.

## License

MIT, see `LICENSE`.
