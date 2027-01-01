# AMDRyzenWatchdog

**Did your AMD Ryzen hackintosh restart, switch off or freeze, and you don't know why?** This tells you, in plain English.

It can also restart the machine by itself when macOS freezes completely, so you don't have to hold the power button. That part is optional and off until you turn it on.

## What you get

After a crash, you run one command and see something like this:

```
Why the machine last reset or powered off:
  - Restart by software (0x06)
  macOS crashed (kernel panic).

Crash report:
  Saved: 2026-12-19 15:23
  What macOS said: Kernel trap at 0xffffff7fa8b24f1b, type 14=page fault
  In plain words: a driver or macOS itself did something invalid, so macOS stopped.
  Running at that moment: WindowServer
  Added kexts involved:
    - org.ChefKiss.NootedRed 1.3.5
  A kext on this list was part of the crash, but isn't always the cause of it.
```

There are two parts:

- **The kext** (a small driver) reads the reset reason that the AMD chipset keeps. It reads it once, when macOS starts.
- **The script** shows that reason as text, and looks for the crash report macOS may have saved.

With the optional restart turned off, the kext only reads. It changes nothing on your machine.

## What you need

- An AMD Ryzen processor (any generation), or another AMD processor based on Zen
- macOS 10.15 or newer
- OpenCore

You don't need Lilu or any other kext.

## Install

1. Download the newest zip from the [Releases](https://github.com/brkbrlz16/AMDRyzenWatchdog/releases) page and unpack it.
2. Copy `AMDRyzenWatchdog.kext` to `EFI/OC/Kexts` on your EFI partition.
3. Add it to `config.plist`, under `Kernel` → `Add`. In [ProperTree](https://github.com/corpnewt/ProperTree), **File → OC Snapshot** does this for you. Its place in the list doesn't matter.
4. Restart.

## See why it restarted

Open Terminal, type `bash ` with a space after it, drag `ryzen-watchdog.sh` into the window and press Return.

These are all the commands:

| Command | What it does |
|---|---|
| `bash ryzen-watchdog.sh` | Shows why the machine last restarted or switched off |
| `bash ryzen-watchdog.sh crash` | Shows the newest crash report, even an old one |
| `bash ryzen-watchdog.sh install` | Starts a history: one line is saved each time you log in |
| `bash ryzen-watchdog.sh history` | Shows that history |
| `bash ryzen-watchdog.sh uninstall` | Stops the history and removes what `install` added |
| `bash ryzen-watchdog.sh test` | Tests the automatic restart. **This resets the machine** |

Your history stays on your Mac. Nothing keeps running in the background. After a crash, the login step may take up to a minute, because it waits for macOS to save the crash report.

### What the reasons mean

| Reason | What usually happened |
|---|---|
| Restart by software | A normal restart, **or** a crash. The next line says which |
| ACPI power state change | A normal shutdown. On some laptops, holding the power button also shows this |
| Power button held for 4 seconds | Someone forced it off |
| Overheated | It switched off to protect itself |
| The CPU shut itself down | A crash so bad that macOS couldn't save a report |
| Uncorrected hardware error | A hardware problem: memory, power, or an unstable undervolt or overclock |
| The hardware watchdog timer ran out | macOS was completely frozen, and the automatic restart did its job |
| No reason recorded | The power was lost, or the BIOS cleared the record |

### If there is a crash report

- **Look at "Added kexts involved" first.** These are the kexts you added yourself. One of them may be the cause, but not always.
- **"HARDWARE FAULT"** means the processor itself reported an error. Undo any undervolt or overclock first, then check the memory and temperatures.
- **No crash report** usually means that macOS was too stuck to save one, or that the power was cut.
- When you ask for help on a forum, attach the file named under "Full report".

## Automatic restart after a freeze (optional)

Sometimes macOS freezes so badly that nothing works, not even the keyboard. Normally it stays like that until you hold the power button.

AMD chipsets have a timer for this, called a **watchdog**. The kext tells it "I'm still alive" every 30 seconds. If macOS freezes, those signals stop, and after 120 seconds the chipset resets the machine.

macOS has its own watchdog, but that is software. It handles most frozen screens and saves a crash report, but it can't run if the core of macOS is stuck. The 120 seconds are there to let macOS try first.

### Turn it on

Save your work first. This part writes to the hardware, and the test resets the machine.

1. Open `AMDRyzenWatchdog.kext/Contents/Info.plist` on your EFI partition. Under `IOKitPersonalities` → `AMDRyzenWatchdog`, set `EnableWatchdog` to `true`.
2. Restart and run the script. It should say `Watchdog: Running`.
3. Close everything and run `bash ryzen-watchdog.sh test`. The machine should reset within two minutes.
4. Run the script again. The reason should be "The hardware watchdog timer ran out", though some machines may record it differently.

**After a real freeze, wait two minutes before you hold the power button.** Otherwise the reason is lost.

### Settings

They are in the same place as `EnableWatchdog`.

| Setting | Default | Allowed |
|---|---|---|
| `EnableWatchdog` | `false` | `true` or `false` |
| `SignalSeconds` | 30 | 5 to 300 |
| `TimeoutSeconds` | 120 | 30 to 600, and at least twice `SignalSeconds` |

If a time isn't allowed, the defaults are used.

### When it can't help

- In the first seconds of startup, before it is running
- While the machine sleeps, is going to sleep, or is just waking up
- During background wakes with the screen off (Power Nap)
- When only the screen is frozen. macOS handles that itself

If macOS freezes on every start, the machine will keep restarting. Pick another entry in the OpenCore picker, or use the boot-arg below.

## Turn it off or remove it

- **Turn it off for now:** add `-ryzenwdoff` to your boot-args. The kext then does nothing at all.
- **Remove it:** run `bash ryzen-watchdog.sh uninstall` if you used the history, then delete the kext from `EFI/OC/Kexts` and `config.plist`.

## Update

Replace the kext and the script with the new ones. The new kext comes with the default settings, so set `EnableWatchdog` again if you use it. If you use the history, run `bash ryzen-watchdog.sh install` again.

Version 0.2.3 only changed the script and this page. The kext is the same as in 0.2.2 and still says 0.2.2.

## Questions

**Is it safe?** By default it only reads. The automatic restart writes to the chipset's timer, but only after it has checked that the chipset is supported and that no other device uses the same address. If something doesn't fit, it stays off and says why.

**I use Windows too. Does that matter?** The reset reason is about whatever ran last. If that was Windows, the reason is about Windows, but "macOS shut down cleanly" is about the last time you used macOS.

**It shows more than one reason.** Some may be left over from earlier restarts. Not every machine clears them.

**Can it read the processor's own error records?** No. macOS clears them at startup, before any kext loads. The script finds hardware errors in the crash report instead.

**Does it work on my machine?** It has been tested on the one below. If you try another, please open an issue with the script's output, whether it works or not.

| Machine | Processor | macOS | Result |
|---|---|---|---|
| Huawei MateBook 16 | Ryzen 7 5800H | 26.7.1 Tahoe | The reset reason, the watchdog test and an 8-hour sleep with background wakes all work |

## Technical details

- **Processors:** AMD family 17h and newer. On anything else the kext reads nothing.
- **The automatic restart needs** AMD's chipset device `1022:790b`, revision 0x51 or newer. Once on, the watchdog also answers at `0xFEB00000`, so the kext stays off if another PCI device uses that address. If the chipset refuses the change, the original values are put back.
- **Sleep:** the watchdog is stopped for sleep, shutdown and restart. It starts again only on a full wake, because macOS doesn't tell kexts like this one about background wakes.
- **Crash reports** are read from `/Library/Logs/DiagnosticReports`. You need an administrator account for that.
- **Old crash reports:** macOS deletes them after a while, but keeps a hidden copy of the last one (`.contents.panic`). The script uses it when the normal report is gone.
- **RyzenResetReason 0.1** was the first version of this kext. Remove it if you still have it.

### Build it yourself

GitHub Actions builds it on every push. On a Mac with Xcode:

```
git clone --depth 1 https://github.com/acidanthera/MacKernelSDK.git
make
```

## Credits

- The register locations, bit meanings and start-up order come from the Linux kernel (`arch/x86/kernel/cpu/amd.c` and `drivers/watchdog/sp5100_tco.c`). No code was copied.
- [MacKernelSDK](https://github.com/acidanthera/MacKernelSDK) by Acidanthera
- Written with Claude (Anthropic) as AI contributor

## License

MIT, see `LICENSE`.
